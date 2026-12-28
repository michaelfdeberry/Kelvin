using FakeItEasy;
using Kelvin.Server.Application;
using Kelvin.Server.Channels;
using Kelvin.Server.Features.Control;
using Kelvin.Server.Features.Notifications;
using Kelvin.Server.Messaging;
using Kelvin.Server.Models;
using Kelvin.Server.Tests.TestHelpers;
using Microsoft.Extensions.Caching.Memory;
using Microsoft.Extensions.Logging.Abstractions;
using Shouldly;
using Xunit;

namespace Kelvin.Server.Tests.Features.Control;

public class EmergencyShutdownTests
{
    [Fact]
    public async Task DisablesThermostatAndPublishesShutdown()
    {
        using var harness = new KelvinContextHarness();
        await using var context = harness.CreateContext();
        context.Thermostats.Add(
            new Models.Thermostat { Mode = RunMode.Automatic, FanEnabled = true }
        );
        await context.SaveChangesAsync();

        var controlChannel = A.Fake<IControlChannel>();
        var dispatcher = A.Fake<IDispatcher>();

        var handler = new EmergencyShutdownHandler(
            context,
            NullLogger<EmergencyShutdownHandler>.Instance,
            new MemoryCache(new MemoryCacheOptions()),
            controlChannel,
            dispatcher
        );

        var result = await handler.HandleAsync(new EmergencyShutdownRequest("sensor failure"));

        result.IsSuccess.ShouldBeTrue();
        A.CallTo(() =>
                controlChannel.WriteAsync(
                    A<ControlMessage>.That.Matches(message =>
                        message.State == ControlState.Disable && message.Reason == "sensor failure"
                    ),
                    A<CancellationToken>._
                )
            )
            .MustHaveHappenedOnceExactly();
        A.CallTo(() =>
                dispatcher.DispatchAsync<SendNotificationRequest, SendNotificationResponse>(
                    A<SendNotificationRequest>.That.Matches(e =>
                        e.Heading == "Emergency Shutdown" && e.Message == "sensor failure"
                    ),
                    A<CancellationToken>._
                )
            )
            .MustHaveHappenedOnceExactly();
        A.CallTo(() =>
                dispatcher.PublishAsync(A<ThermostatConfigChangedEvent>._, A<CancellationToken>._)
            )
            .MustHaveHappenedOnceExactly();

        await using var readContext = harness.CreateContext();
        var thermostat = readContext.Thermostats.Single();
        thermostat.Mode.ShouldBe(RunMode.Disabled);
        thermostat.FanEnabled.ShouldBeFalse();
    }

    [Theory]
    [InlineData(true, false, false)]
    [InlineData(true, true, true)]
    [InlineData(false, false, true)]
    public async Task RaisesBannerOnlyWhenNoneIsActive(
        bool existingIsBanner,
        bool existingIsDismissed,
        bool expectBanner
    )
    {
        using var harness = new KelvinContextHarness();
        await using var context = harness.CreateContext();
        context.Thermostats.Add(new Models.Thermostat { Mode = RunMode.Automatic });
        context.Notifications.Add(
            new Notification
            {
                Message = "Existing",
                Banner = existingIsBanner,
                DeletedAt = existingIsDismissed ? harness.Time.GetUtcNow() : null,
            }
        );
        await context.SaveChangesAsync();
        var dispatcher = A.Fake<IDispatcher>();

        await new EmergencyShutdownHandler(
            context,
            NullLogger<EmergencyShutdownHandler>.Instance,
            new MemoryCache(new MemoryCacheOptions()),
            A.Fake<IControlChannel>(),
            dispatcher
        ).HandleAsync(new EmergencyShutdownRequest("sensor failure"));

        A.CallTo(() =>
                dispatcher.DispatchAsync<SendNotificationRequest, SendNotificationResponse>(
                    A<SendNotificationRequest>.That.Matches(e => e.Banner == true),
                    A<CancellationToken>._
                )
            )
            .MustHaveHappened(expectBanner ? 1 : 0, Times.Exactly);
        await using var readContext = harness.CreateContext();
        readContext.Thermostats.Single().Mode.ShouldBe(RunMode.Disabled);
    }
}
