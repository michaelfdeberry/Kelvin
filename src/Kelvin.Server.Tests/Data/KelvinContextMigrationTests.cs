using Kelvin.Server.Data;
using Kelvin.Server.Tests.TestHelpers;
using Microsoft.EntityFrameworkCore;
using Shouldly;
using Xunit;

namespace Kelvin.Server.Tests.Data;

public class KelvinContextMigrationTests
{
    [Fact]
    public async Task ExistingDatabaseWithNoHistoryIsBaselinedToAllMigrations()
    {
        using var harness = new KelvinContextHarness();
        await using var context = harness.CreateContext();

        context.Database.GetAppliedMigrations().ShouldBeEmpty();

        await KelvinContext.BaselineExistingDatabaseAsync(context);

        var migrations = context.Database.GetMigrations();
        var applied = await context.Database.GetAppliedMigrationsAsync();
        applied.ShouldBe(migrations);

        await context.Database.MigrateAsync();
        (await context.Database.GetPendingMigrationsAsync()).ShouldBeEmpty();
    }

    [Fact]
    public async Task ExistingDatabaseWithMigrationHistoryKeepsNormalMigrationHandling()
    {
        using var harness = new KelvinContextHarness();
        await using var context = harness.CreateContext();

        await KelvinContext.BaselineExistingDatabaseAsync(context);
        await context.Database.MigrateAsync();

        var appliedBefore = await context.Database.GetAppliedMigrationsAsync();
        await KelvinContext.BaselineExistingDatabaseAsync(context);
        var appliedAfter = await context.Database.GetAppliedMigrationsAsync();

        appliedAfter.ShouldBe(appliedBefore);
    }
}
