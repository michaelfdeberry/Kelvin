using Kelvin.Server.Application;
using Kelvin.Server.Data;
using Microsoft.EntityFrameworkCore;

namespace Kelvin.Server.Features.Notifications;

/// <summary>Dismisses every active notification at startup, when the services that raised them have lost track of them.</summary>
/// <remarks>
/// No dismissal events are published: nothing is connected yet, and an event per row could flood the panels' bounded
/// outbound queue. Browsers reconcile from the snapshot when they reconnect, and panels when they wake.
/// </remarks>
public record DismissAllNotificationsRequest : IRequest;

public class DismissAllNotificationsHandler(KelvinContext context, TimeProvider time) : IHandler<DismissAllNotificationsRequest>
{
  public async Task<Result> HandleAsync(DismissAllNotificationsRequest request, CancellationToken ct = default)
  {
    // Bulk updates bypass EntityUpdateInterceptor, so the audit timestamps are set here.
    var now = time.GetUtcNow();
    await context
      .Notifications.Where(notification => notification.DeletedAt == null)
      .ExecuteUpdateAsync(
        update => update.SetProperty(notification => notification.DeletedAt, now).SetProperty(notification => notification.UpdatedAt, now),
        ct
      );

    return Result.Success();
  }
}

public class DismissAllNotificationsRegistration : IRegistration
{
  public void Register(IServiceCollection services)
  {
    services.AddScoped<IHandler<DismissAllNotificationsRequest>, DismissAllNotificationsHandler>();
  }
}
