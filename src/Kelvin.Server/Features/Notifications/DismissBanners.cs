using Kelvin.Server.Application;
using Kelvin.Server.Data;
using Kelvin.Server.Messaging;
using Microsoft.EntityFrameworkCore;

namespace Kelvin.Server.Features.Notifications;

/// <summary>Dismisses every active banner and tells connected clients to remove it.</summary>
public record DismissBannersRequest : IRequest;

public class DismissBannersHandler(KelvinContext context, IDispatcher dispatcher) : IHandler<DismissBannersRequest>
{
  public async Task<Result> HandleAsync(DismissBannersRequest request, CancellationToken ct = default)
  {
    var banners = await context
      .Notifications.Where(notification => notification.DeletedAt == null && notification.Banner == true)
      .ToListAsync(ct);

    if (banners.Count == 0)
      return Result.Success();

    context.Notifications.RemoveRange(banners);
    await context.SaveChangesAsync(ct);

    foreach (var banner in banners)
    {
      await dispatcher.PublishAsync(new DismissNotificationEvent(banner.Id), ct);
    }

    return Result.Success();
  }
}

public class DismissBannersRegistration : IRegistration
{
  public void Register(IServiceCollection services)
  {
    services.AddScoped<IHandler<DismissBannersRequest>, DismissBannersHandler>();
  }
}
