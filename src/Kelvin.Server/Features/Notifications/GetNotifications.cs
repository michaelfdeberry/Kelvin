using Kelvin.Server.Application;
using Kelvin.Server.Data;
using Kelvin.Server.Models;
using Microsoft.EntityFrameworkCore;

namespace Kelvin.Server.Features.Notifications;

public record GetNotificationsRequest(int? ToastLimit = null) : IRequest<GetNotificationsResponse>;

public record GetNotificationsResponse(IReadOnlyList<Notification> Toasts, Notification? Banner);

public static class GetNotificationsErrors
{
  public static readonly Error DefaultError = new("GetNotifications.Failed", "An error occurred processing the request.");
}

public class GetNotificationsHandler(KelvinContext context) : IHandler<GetNotificationsRequest, GetNotificationsResponse>
{
  public async Task<Result<GetNotificationsResponse>> HandleAsync(GetNotificationsRequest request, CancellationToken ct = default)
  {
    // Toasts with a timeout are transient. Clients treat a missing or zero duration as staying up until dismissed.
    IQueryable<Notification> toastsQuery = context
      .Notifications.AsNoTracking()
      .Where(notification => notification.DeletedAt == null && notification.Banner != true)
      .Where(notification => notification.Duration == null || notification.Duration <= 0)
      .OrderByDescending(notification => notification.CreatedAt);

    if (request.ToastLimit is int limit)
      toastsQuery = toastsQuery.Take(limit);

    var toasts = await toastsQuery.ToListAsync(ct);

    var banner = await context
      .Notifications.AsNoTracking()
      .Where(notification => notification.DeletedAt == null && notification.Banner == true)
      .OrderByDescending(notification => notification.CreatedAt)
      .FirstOrDefaultAsync(ct);

    return Result<GetNotificationsResponse>.Success(new GetNotificationsResponse(toasts, banner));
  }
}

public class GetNotificationsRegistration : IRegistration
{
  public void Register(IServiceCollection services)
  {
    services.AddScoped<IHandler<GetNotificationsRequest, GetNotificationsResponse>, GetNotificationsHandler>();
  }
}
