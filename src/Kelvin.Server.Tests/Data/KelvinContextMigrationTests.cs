using Kelvin.Server.Data;
using Microsoft.Data.Sqlite;
using Microsoft.EntityFrameworkCore;
using Microsoft.EntityFrameworkCore.Infrastructure;
using Microsoft.EntityFrameworkCore.Migrations;
using Shouldly;
using Xunit;

namespace Kelvin.Server.Tests.Data;

public class KelvinContextMigrationTests
{
    [Theory]
    [InlineData(true)]
    [InlineData(false)]
    public async Task GatewayTimingMigrationPreservesOtherData(bool hasMigrationHistory)
    {
        await using var connection = new SqliteConnection("Data Source=:memory:");
        await connection.OpenAsync();
        var options = new DbContextOptionsBuilder<KelvinContext>().UseSqlite(connection).Options;
        await using var context = new KelvinContext(options);
        var migrator = context.GetService<IMigrator>();
        await migrator.MigrateAsync("20261110232931_AddThermostatFanMode");
        await context.Database.ExecuteSqlRawAsync(
            """
            INSERT INTO "Gateways" ("Id", "MacAddress", "HeatingPin", "CreatedAt", "MinimumOffDurationMinutes", "MinimumOnDurationMinutes")
            VALUES ('00000000-0000-0000-0000-000000000001', 'aa:bb:cc:dd:ee:ff', 17, 0, 10, 4)
            """
        );

        if (!hasMigrationHistory)
            await context.Database.ExecuteSqlRawAsync("DROP TABLE \"__EFMigrationsHistory\"");

        await KelvinContext.BaselineExistingDatabaseAsync(context);
        (await context.Database.GetPendingMigrationsAsync()).ShouldContain(
            "20261122052122_RemoveGatewayTimingSettings"
        );
        await context.Database.MigrateAsync();

        (await context.Database.GetPendingMigrationsAsync()).ShouldBeEmpty();
        var gateway = await context.Gateways.SingleAsync();
        gateway.MacAddress.ShouldBe("aa:bb:cc:dd:ee:ff");
        gateway.HeatingPin.ShouldBe(17);

        await using var command = connection.CreateCommand();
        command.CommandText = "SELECT name FROM pragma_table_info('Gateways')";
        await using var reader = await command.ExecuteReaderAsync();
        var columns = new List<string>();
        while (await reader.ReadAsync())
            columns.Add(reader.GetString(0));
        columns.ShouldNotContain("MinimumOffDurationMinutes");
        columns.ShouldNotContain("MinimumOnDurationMinutes");
    }

    [Fact]
    public async Task ExistingDatabaseWithMigrationHistoryKeepsNormalMigrationHandling()
    {
        await using var connection = new SqliteConnection("Data Source=:memory:");
        await connection.OpenAsync();
        var options = new DbContextOptionsBuilder<KelvinContext>().UseSqlite(connection).Options;
        await using var context = new KelvinContext(options);
        await context.GetService<IMigrator>().MigrateAsync("20261110232931_AddThermostatFanMode");

        var appliedBefore = await context.Database.GetAppliedMigrationsAsync();
        await KelvinContext.BaselineExistingDatabaseAsync(context);
        var appliedAfter = await context.Database.GetAppliedMigrationsAsync();

        appliedAfter.ShouldBe(appliedBefore);
    }
}
