using Kelvin.Server.Application;
using Microsoft.AspNetCore.SignalR;

namespace Kelvin.Server.Hubs;

/// <summary>
/// The single envelope every real-time push is wrapped in; <see cref="Type" /> discriminates the payload shape.
/// </summary>
public record RealtimeMessage(string Type, object? Payload);

/// <summary>The <see cref="RealtimeMessage.Type" /> values the client knows how to handle.</summary>
public static class RealtimeMessageTypes
{
  public const string ControlStateChanged = "ControlStateChanged";
  public const string ThermostatSettingsChanged = "ThermostatSettingsChanged";
  public const string SensorsSettingsChanged = "SensorsSettingsChanged";
  public const string SensorChanged = "SensorChanged";
  public const string SensorDeleted = "SensorDeleted";
  public const string DevicesSettingsChanged = "DevicesSettingsChanged";
  public const string DeviceChanged = "DeviceChanged";
  public const string DeviceDeleted = "DeviceDeleted";
  public const string DeviceStateChanged = "DeviceStateChanged";
  public const string RelayStatesChanged = "RelayStatesChanged";
  public const string WeatherForecastChanged = "WeatherForecastChanged";
  public const string EnvironmentReadingChanged = "EnvironmentReadingChanged";
  public const string NotificationSnapshot = "NotificationSnapshot";
  public const string NotificationSent = "NotificationSent";
  public const string NotificationDismissed = "NotificationDismissed";
  public const string PreferencesChanged = "PreferencesChanged";
}

public interface IRealtimeClient
{
  Task Receive(RealtimeMessage message);
}

/// <summary>
/// Pushes every server->client real-time update over a single connection so the UI does not have to poll, and
/// does not need a separate hub per concern.
/// </summary>
/// <remarks>
/// Broadcast only - clients subscribe and listen, there is nothing they can invoke. Anything that changes the
/// system goes through the API so it passes the same handlers and safety guards.
/// </remarks>
public class RealtimeHub(RealtimeSnapshots snapshots) : Hub<IRealtimeClient>
{
  // Updates are only pushed on change, so a new (or reconnected) client is sent everything up front rather than pulling it.
  public override async Task OnConnectedAsync()
  {
    foreach (var message in await snapshots.AllAsync(Context.ConnectionAborted))
    {
      await Clients.Caller.Receive(message);
    }

    await base.OnConnectedAsync();
  }
}

public class RealtimeHubEndpoint : IEndpointMapper
{
  public void MapEndpoint(IEndpointRouteBuilder app)
  {
    app.MapHub<RealtimeHub>("/hubs/realtime");
  }
}
