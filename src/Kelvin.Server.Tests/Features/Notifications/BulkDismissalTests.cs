using FakeItEasy;
using Kelvin.Server.Application;
using Kelvin.Server.Features.Notifications;
using Kelvin.Server.Messaging;
using Kelvin.Server.Models;
using Kelvin.Server.Tests.TestHelpers;
using Shouldly;
using Xunit;

namespace Kelvin.Server.Tests.Features.Notifications;

public class BulkDismissalTests
{
    [Fact]
    public async Task DismissBanners_DismissesAndPublishesEveryActiveBannerButLeavesToasts()
    {
        using var harness = new KelvinContextHarness();
        await using var context = harness.CreateContext();
        var banners = new[]
        {
            new Notification { Message = "First", Banner = true },
            new Notification { Message = "Second", Banner = true },
        };
        context.Notifications.AddRange(banners);
        context.Notifications.Add(new Notification { Message = "Toast" });
        await context.SaveChangesAsync();
        var published = new List<Guid>();
        var dispatcher = A.Fake<IDispatcher>();
        A.CallTo(() =>
                dispatcher.PublishAsync(A<DismissNotificationEvent>._, A<CancellationToken>._)
            )
            .Invokes(
                (DismissNotificationEvent value, CancellationToken _) =>
                    published.Add(value.NotificationId)
            );

        await new DismissBannersHandler(context, dispatcher).HandleAsync(
            new DismissBannersRequest()
        );

        published.ShouldBe(banners.Select(banner => banner.Id), ignoreOrder: true);
        await using var readContext = harness.CreateContext();
        readContext
            .Notifications.Where(notification => notification.DeletedAt == null)
            .Select(notification => notification.Message)
            .ShouldBe(["Toast"]);
    }

    [Fact]
    public async Task DismissAll_DismissesActiveNotificationsWithoutRestampingDismissedOnes()
    {
        using var harness = new KelvinContextHarness();
        await using var context = harness.CreateContext();
        var dismissedAt = harness.Time.GetUtcNow();
        context.Notifications.AddRange(
            new Notification { Message = "Toast" },
            new Notification { Message = "Banner", Banner = true },
            new Notification { Message = "Dismissed", DeletedAt = dismissedAt }
        );
        await context.SaveChangesAsync();
        harness.Time.Advance(TimeSpan.FromHours(1));
        var restartedAt = harness.Time.GetUtcNow();

        await new DismissAllNotificationsHandler(context, harness.Time).HandleAsync(
            new DismissAllNotificationsRequest()
        );

        await using var readContext = harness.CreateContext();
        var deletedAt = readContext.Notifications.ToDictionary(n => n.Message, n => n.DeletedAt);
        deletedAt["Toast"].ShouldBe(restartedAt);
        deletedAt["Banner"].ShouldBe(restartedAt);
        deletedAt["Dismissed"].ShouldBe(dismissedAt);
    }
}
