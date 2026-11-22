using Kelvin.Server.Models;
using Microsoft.EntityFrameworkCore;
using Microsoft.EntityFrameworkCore.Storage.ValueConversion;

namespace Kelvin.Server.Data;

public class KelvinContext(DbContextOptions<KelvinContext> options) : DbContext(options)
{
  public DbSet<Gateway> Gateways => Set<Gateway>();

  public DbSet<Sensor> Sensors => Set<Sensor>();

  public DbSet<SensorPacket> SensorPackets => Set<SensorPacket>();

  public DbSet<Hmi> Hmis => Set<Hmi>();

  public DbSet<Preferences> Preferences => Set<Preferences>();

  public DbSet<Thermostat> Thermostats => Set<Thermostat>();

  public DbSet<SetPoint> SetPoints => Set<SetPoint>();

  public DbSet<Schedule> Schedules => Set<Schedule>();

  public DbSet<ControlStateChange> ControlStateChanges => Set<ControlStateChange>();

  public DbSet<Notification> Notifications => Set<Notification>();

  public DbSet<Device> Devices => Set<Device>();

  public static string ResolveSqliteConnectionString(IConfiguration configuration)
  {
    var databaseDirectory = Path.Combine(System.Environment.GetFolderPath(System.Environment.SpecialFolder.UserProfile), "kelvin");
    var databasePath = Path.Combine(databaseDirectory, "kelvin.db");

    if (!string.IsNullOrWhiteSpace(databaseDirectory))
    {
      Directory.CreateDirectory(databaseDirectory);
    }

    return $"Data Source={databasePath}";
  }

  /// <summary>
  /// Registers an existing, pre-migration database with EF Core using the last schema supported by the legacy baseline.
  /// Databases that already have EF migration history are left to <see cref="RelationalDatabaseFacadeExtensions.MigrateAsync"/> for
  /// normal pending-migration handling.
  /// </summary>
  public static async Task BaselineExistingDatabaseAsync(KelvinContext context, CancellationToken cancellationToken = default)
  {
    var connection = context.Database.GetDbConnection();
    if (connection.State != System.Data.ConnectionState.Open)
    {
      await connection.OpenAsync(cancellationToken);
    }

    await using var command = connection.CreateCommand();
    command.CommandText = """
      SELECT COUNT(1)
      FROM sqlite_master
      WHERE type = 'table'
        AND name NOT LIKE 'sqlite_%'
        AND name <> '__EFMigrationsHistory';
      """;
    var userTableCount = Convert.ToInt32(await command.ExecuteScalarAsync(cancellationToken) ?? 0);
    if (userTableCount == 0)
    {
      return;
    }

    var appliedMigrations = await context.Database.GetAppliedMigrationsAsync(cancellationToken);
    if (appliedMigrations.Any())
    {
      return;
    }

    const string legacyBaseline = "20261110232931_AddThermostatFanMode";
    var migrations = context.Database.GetMigrations().TakeWhile(migration => string.CompareOrdinal(migration, legacyBaseline) <= 0).ToList();
    if (!migrations.Contains(legacyBaseline))
      throw new InvalidOperationException($"Legacy baseline migration {legacyBaseline} was not found.");

    await context.Database.ExecuteSqlRawAsync(
      """
      CREATE TABLE IF NOT EXISTS "__EFMigrationsHistory" (
        "MigrationId" TEXT NOT NULL CONSTRAINT "PK___EFMigrationsHistory" PRIMARY KEY,
        "ProductVersion" TEXT NOT NULL
      );
      """,
      cancellationToken
    );

    var productVersion = typeof(DbContext).Assembly.GetName().Version?.ToString() ?? "10.0.10";
    await using var transaction = await connection.BeginTransactionAsync(cancellationToken);
    foreach (var migration in migrations)
    {
      await using var insertCommand = connection.CreateCommand();
      insertCommand.Transaction = transaction;
      insertCommand.CommandText =
        """
        INSERT OR IGNORE INTO "__EFMigrationsHistory" ("MigrationId", "ProductVersion")
        VALUES ($migrationId, $productVersion);
        """;
      var migrationParameter = insertCommand.CreateParameter();
      migrationParameter.ParameterName = "$migrationId";
      migrationParameter.Value = migration;
      insertCommand.Parameters.Add(migrationParameter);
      var productVersionParameter = insertCommand.CreateParameter();
      productVersionParameter.ParameterName = "$productVersion";
      productVersionParameter.Value = productVersion;
      insertCommand.Parameters.Add(productVersionParameter);
      await insertCommand.ExecuteNonQueryAsync(cancellationToken);
    }
    await transaction.CommitAsync(cancellationToken);
  }

  protected override void ConfigureConventions(ModelConfigurationBuilder configurationBuilder)
  {
    base.ConfigureConventions(configurationBuilder);

    // SQLite has no native DateTimeOffset. The provider's default TEXT mapping cannot be ordered or range
    // filtered in SQL, which the history and statistics queries depend on, so store the binary form instead -
    // it is a single integer whose ordering matches the underlying instant.
    configurationBuilder.Properties<DateTimeOffset>().HaveConversion<DateTimeOffsetToBinaryConverter>();
  }

  protected override void OnModelCreating(ModelBuilder modelBuilder)
  {
    base.OnModelCreating(modelBuilder);

    var entityTypes = typeof(Entity)
      .Assembly.GetTypes()
      .Where(type => type != typeof(Entity) && typeof(Entity).IsAssignableFrom(type) && type.IsClass && !type.IsAbstract)
      .Where(type => string.Equals(type.Namespace, typeof(Entity).Namespace, StringComparison.Ordinal))
      .OrderBy(type => type.Name)
      .ToList();

    foreach (var entityType in entityTypes)
    {
      modelBuilder.Entity(entityType);
    }

    modelBuilder.Entity<Device>().HasDiscriminator<DeviceType>("Type").HasValue<HumidifierDevice>(DeviceType.Humidifier);

    modelBuilder
      .Entity<Thermostat>()
      .Property(thermostat => thermostat.FanMode)
      .HasDefaultValue(FanMode.CoolingOnly)
      .HasSentinel(FanMode.CoolingOnly);

    // The history is always read as a timeline for one axis over a date range.
    modelBuilder.Entity<ControlStateChange>().HasIndex(change => new { change.Kind, change.CreatedAt });

    // Analytics aggregates a range of packets into periods; without this every period query is a full table scan.
    modelBuilder.Entity<SensorPacket>().HasIndex(packet => packet.CreatedAt);
  }
}
