using Kelvin.Server.Application;
using Kelvin.Server.Channels;
using Kelvin.Server.Data;
using Kelvin.Server.Features.Notifications;
using Kelvin.Server.Features.Thermostat;
using Kelvin.Server.Messaging;
using Kelvin.Server.Models;
using Microsoft.EntityFrameworkCore;
using Microsoft.Extensions.Caching.Memory;

namespace Kelvin.Server.Features.Control;

public record EmergencyShutdownRequest(string Reason) : IRequest;

public class EmergencyShutdownHandler(
  KelvinContext context,
  ILogger<EmergencyShutdownHandler> logger,
  IMemoryCache cache,
  IControlChannel controlChannel,
  IDispatcher dispatcher
) : IHandler<EmergencyShutdownRequest>
{
  public async Task<Result> HandleAsync(EmergencyShutdownRequest request, CancellationToken ct = default)
  {
    logger.LogCritical("Emergency shutdown requested: {Reason}", request.Reason);
    await controlChannel.WriteAsync(new ControlMessage(ControlState.Disable, Reason: request.Reason), ct);

    // update the thermostat outside of the update thermostat handler to
    // prevent sending multiple control messages for the same state change.
    var thermostat = await context.Thermostats.Include(t => t.SetPoints).Include(t => t.Schedules).FirstAsync(ct);
    thermostat.Mode = RunMode.Disabled;
    thermostat.FanEnabled = false;
    await context.SaveChangesAsync(ct);
    cache.Remove(ThermostatCache.Key);

    // The sensor health check requests a shutdown on every pass while sensors are offline. Banners are only raised for
    // emergencies, so any active one already tells the user to intervene.
    var hasActiveBanner = await context.Notifications.AnyAsync(n => n.DeletedAt == null && n.Banner == true, ct);
    if (!hasActiveBanner)
    {
      var notification = new SendNotificationRequest(request.Reason, NotificationType.Error, Heading: "Emergency Shutdown", Banner: true);
      await dispatcher.DispatchAsync<SendNotificationRequest, SendNotificationResponse>(notification, ct);
    }

    await dispatcher.PublishAsync(new ThermostatConfigChangedEvent(thermostat), ct);

    return Result.Success();
  }
}

public class EmergencyShutdownRegistration : IRegistration
{
  public void Register(IServiceCollection services)
  {
    services.AddScoped<IHandler<EmergencyShutdownRequest>, EmergencyShutdownHandler>();
  }
}
