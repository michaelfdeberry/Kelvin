using System.Collections.Concurrent;
using Kelvin.Server.Application;
using Kelvin.Server.Channels;
using Kelvin.Server.Features.Control;
using Kelvin.Server.Features.Notifications;
using Kelvin.Server.Features.Sensors;
using Kelvin.Server.Messaging;
using Kelvin.Server.Models;

namespace Kelvin.Server.Services;

public class SensingService(
  ILogger<SensingService> logger,
  ISensorPacketChannel sensorPacketChannel,
  IEnvironmentReplayChannel environmentReplayChannel,
  IDispatcher dispatcher,
  TimeProvider time
) : BackgroundService
{
  // The sensors poll every 30 seconds and push updates only if there are changes greater than the margin of error of the sensor (mostly).
  // Otherwise it will check-in every 5 minutes to ensure the sensor is still alive and sending data.
  private const int SENSOR_HEARTBEAT_INTERVAL_MS = 5 * 60 * 1000; // 5 minutes

  // If we haven't received a packet from a sensor in 15 minutes, we consider it offline and remove it from the environment reading.
  // For now, this will be 3 times the check-in interval. The UI will show the sensor offline if the last update was more than 5 minutes ago,
  // but it's kept enabled just in case it comes back.
  private const int SENSOR_TIMEOUT_MS = 3 * SENSOR_HEARTBEAT_INTERVAL_MS;

  private readonly Guid subscriberId = Guid.NewGuid();

  private EnvironmentReading? _environment;

  private readonly ConcurrentDictionary<Guid, DateTimeOffset> _enabledSensorsWithoutReadings = new();

  private readonly SemaphoreSlim _environmentLock = new(1, 1);

  protected override async Task ExecuteAsync(CancellationToken stoppingToken)
  {
    await RestoreReadingsAsync(stoppingToken);

    var monitorSensorHealthTask = MonitorSensorHealthAsync(stoppingToken);
    var listenForSensorPacketsTask = ListenForSensorPacketsAsync(stoppingToken);
    var listenForEnvironmentReplayTask = ListenForEnvironmentReplayAsync(stoppingToken);

    await Task.WhenAll(monitorSensorHealthTask, listenForSensorPacketsTask, listenForEnvironmentReplayTask);
  }

  private async Task RestoreReadingsAsync(CancellationToken stoppingToken)
  {
    try
    {
      // A scenario I encountered after an update/restart.
      // My set points was at 70, the average before the restart was ~71, but the first reading was 68.
      // The heat turned on and turned off shortly after the other readings came in. It could be up to 5 minutes
      // before all sensor report in again and they will come in staggered, the control service protections would
      // prevent short cycling, but restoring the last known good readings would prevent that single blip.
      var lastReadingResponse = await dispatcher.DispatchAsync<GetLatestReadingsRequest, GetLatestReadingsResponse>(
        new GetLatestReadingsRequest(),
        stoppingToken
      );

      lastReadingResponse.EnsureSuccess();

      // Only restore if all readings are recent.
      var cutoff = DateTimeOffset.Now - TimeSpan.FromMilliseconds(SENSOR_TIMEOUT_MS);
      var allRecent = lastReadingResponse.Value!.Reading.Areas.All(r => r.Value.CreatedAt > cutoff);
      if (allRecent)
      {
        logger.LogInformation("Restoring last known good readings.");
        _environment = lastReadingResponse.Value.Reading;
      }
    }
    catch (Exception ex)
    {
      logger.LogError(ex, "Failed to restore readings.");
    }
  }

  private async Task ListenForEnvironmentReplayAsync(CancellationToken stoppingToken)
  {
    while (!stoppingToken.IsCancellationRequested)
    {
      try
      {
        var replaySignal = await environmentReplayChannel.ReadAsync(subscriberId, stoppingToken);
        if (replaySignal)
        {
          await _environmentLock.WaitAsync(stoppingToken);
          try
          {
            // Process the last reading to determine, done so the thermostat service will reevaluate
            // the reading to determine if there should be a state change.
            await UpdateReadingsAsync(stoppingToken);
          }
          finally
          {
            _environmentLock.Release();
          }
        }
      }
      catch (OperationCanceledException)
      {
        logger.LogInformation("SensingService is stopping due to cancellation.");
      }
      catch (Exception ex)
      {
        logger.LogError(ex, "An error occurred in SensingService while listening for environment replay signals.");
      }
    }
  }

  private async Task MonitorSensorHealthAsync(CancellationToken stoppingToken)
  {
    while (!stoppingToken.IsCancellationRequested)
    {
      try
      {
        await Task.Delay(TimeSpan.FromMilliseconds(SENSOR_HEARTBEAT_INTERVAL_MS), time, stoppingToken);

        var sensorsResponse = await dispatcher.DispatchAsync<GetSensorsRequest, GetSensorsResponse>(new GetSensorsRequest(), stoppingToken);
        sensorsResponse.EnsureSuccess();

        var sensors = sensorsResponse.Value!.Sensors;
        var requiresUpdate = false;

        await _environmentLock.WaitAsync(stoppingToken);
        try
        {
          _environment ??= new();
          requiresUpdate = await PruneEnvironmentReadingAsync(sensors, stoppingToken);
        }
        finally
        {
          _environmentLock.Release();
        }

        if (requiresUpdate)
        {
          await UpdateReadingsAsync(stoppingToken);
        }
      }
      catch (OperationCanceledException)
      {
        logger.LogInformation("SensingService is stopping due to cancellation.");
      }
      catch (Exception ex)
      {
        logger.LogError(ex, "An error occurred in SensingService while monitoring sensor health.");
      }
    }
  }

  private async Task ListenForSensorPacketsAsync(CancellationToken stoppingToken)
  {
    while (!stoppingToken.IsCancellationRequested)
    {
      try
      {
        var sensorPacket = await sensorPacketChannel.ReadAsync(subscriberId, stoppingToken);
        if (sensorPacket is null)
          continue;

        if (sensorPacket.SensorId is null)
          continue;

        var sensorsResponse = await dispatcher.DispatchAsync<GetSensorsRequest, GetSensorsResponse>(new GetSensorsRequest(), stoppingToken);
        sensorsResponse.EnsureSuccess();

        var sensors = sensorsResponse.Value!.Sensors;
        if (sensors.Any(s => s.Id == sensorPacket.SensorId && !s.Enabled))
        {
          logger.LogWarning("Received a sensor packet from a disabled sensor (ID: {SensorId}). Ignoring.", sensorPacket.SensorId);
          continue;
        }

        await _environmentLock.WaitAsync(stoppingToken);
        try
        {
          _environment ??= new();
          _environment.Areas.AddOrUpdate(sensorPacket.SensorId.Value, sensorPacket, (_, _) => sensorPacket);
          _enabledSensorsWithoutReadings.TryRemove(sensorPacket.SensorId.Value, out _);

          await PruneEnvironmentReadingAsync(sensors, stoppingToken);
        }
        finally
        {
          _environmentLock.Release();
        }

        await UpdateReadingsAsync(stoppingToken);
      }
      catch (OperationCanceledException)
      {
        logger.LogInformation("SensingService is stopping due to cancellation.");
      }
      catch (Exception ex)
      {
        logger.LogError(ex, "An error occurred in SensingService while processing sensor packets.");
      }
    }
  }

  private async Task<bool> PruneEnvironmentReadingAsync(IEnumerable<SensorResponse> sensors, CancellationToken stoppingToken)
  {
    if (_environment is null)
      return false;

    var disabledSensors = sensors.Where(s => !s.Enabled).Select(s => s.Id).ToHashSet();
    var removedDisabled = disabledSensors.Count(id => _environment.Areas.TryRemove(id, out _));
    if (removedDisabled > 0)
    {
      logger.LogInformation("Removed {Count} disabled sensors from environment reading.", removedDisabled);
    }

    var now = time.GetUtcNow();
    // if there are enabled sensors without readings, cache them so we can check if they come back online later
    var sensorsWithoutReadings = sensors.Where(x => x.Enabled && !_environment.Areas.ContainsKey(x.Id)).Select(x => x.Id).ToList();
    foreach (var sensorId in sensorsWithoutReadings)
    {
      _enabledSensorsWithoutReadings.TryAdd(sensorId, now);
    }

    var timedOutSensors = _environment.Areas.Where(p => (now - p.Value.CreatedAt).TotalMilliseconds > SENSOR_TIMEOUT_MS).Select(p => p.Key).ToList();
    var sensorsWithoutUpdates = _enabledSensorsWithoutReadings
      .Where(p => (now - p.Value).TotalMilliseconds > SENSOR_TIMEOUT_MS)
      .Select(p => p.Key)
      .ToList();

    var sensorsToCleanup = timedOutSensors.Union(sensorsWithoutUpdates).ToList();
    if (sensorsToCleanup.Count > 0)
    {
      foreach (var sensorId in sensorsToCleanup)
      {
        _enabledSensorsWithoutReadings.TryRemove(sensorId, out _);
        _environment.Areas.TryRemove(sensorId, out _);

        await dispatcher.DispatchAsync(new DisableSensorRequest(sensorId), stoppingToken);

        var sensor = sensors.FirstOrDefault(s => s.Id == sensorId);
        await dispatcher.DispatchAsync<SendNotificationRequest, SendNotificationResponse>(
          new SendNotificationRequest(
            $"Sensor '{sensor?.Name ?? sensorId.ToString()}' has been disabled due to inactivity.",
            NotificationType.Warning
          ),
          stoppingToken
        );
      }

      logger.LogInformation("Removed {Count} timed out sensors from environment reading.", sensorsToCleanup.Count);
    }

    if (_environment.Areas.IsEmpty)
    {
      await dispatcher.DispatchAsync(new EmergencyShutdownRequest("All sensors are offline, entering fail-safe mode."), stoppingToken);
      _environment = new();
    }

    return removedDisabled > 0 || sensorsToCleanup.Count > 0;
  }

  private async Task UpdateReadingsAsync(CancellationToken stoppingToken)
  {
    if (_environment?.Areas.IsEmpty ?? true)
      return;

    var sensorsResponse = await dispatcher.DispatchAsync<GetSensorsRequest, GetSensorsResponse>(new GetSensorsRequest(), stoppingToken);
    sensorsResponse.EnsureSuccess();

    _environment.Timestamp = time.GetUtcNow();
    _environment.TemperatureC = _environment.Areas.Values.Average(p => p.TemperatureC);

    var humiditySensorIds = sensorsResponse.Value!.Sensors.Where(s => s.HasHumiditySensor).Select(s => s.Id).ToHashSet();
    var co2SensorIds = sensorsResponse.Value!.Sensors.Where(s => s.HasCO2Sensor).Select(s => s.Id).ToHashSet();

    var humidityReadings = _environment.Areas.Values.Where(p => p.SensorId.HasValue && humiditySensorIds.Contains(p.SensorId.Value));
    _environment.HumidityPercentage = humidityReadings.Any() ? humidityReadings.Average(p => p.HumidityPercentage) : 0;

    var co2Readings = _environment.Areas.Values.Where(p => p.SensorId.HasValue && co2SensorIds.Contains(p.SensorId.Value));
    _environment.CO2LevelPpm = co2Readings.Any() ? (float)co2Readings.Average(p => p.CO2LevelPpm) : 0;

    await dispatcher.PublishAsync(new EnvironmentReadingChangedEvent(_environment.Clone()), stoppingToken);
  }
}
