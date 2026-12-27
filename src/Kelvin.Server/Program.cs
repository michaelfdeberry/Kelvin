using System.Text.Json.Serialization;
using Kelvin.Server.Application;
using Kelvin.Server.Data;
using Kelvin.Server.Features.Notifications;
using Kelvin.Server.Integration.GeoCoding;
using Kelvin.Server.Integration.Weather;
using Kelvin.Server.Messaging;
using Kelvin.Server.Services;
using Microsoft.AspNetCore.Http.Json;
using Microsoft.EntityFrameworkCore;

var builder = WebApplication.CreateBuilder(args);

const string DevelopmentCorsPolicy = "DevelopmentCors";
var developmentCorsOrigins = builder.Configuration.GetSection("Cors:AllowedOrigins").Get<string[]>()
  ?? ["http://localhost:5173", "https://localhost:5173", "http://127.0.0.1:5173", "https://127.0.0.1:5173"];

// Add services to the container.
// Learn more about configuring OpenAPI at https://aka.ms/aspnet/openapi
builder.Services.AddOpenApi();
builder.Services.AddMemoryCache();
if (builder.Environment.IsDevelopment())
{
  builder.Services.AddCors(options =>
  {
    options.AddPolicy(DevelopmentCorsPolicy, policy =>
    {
      policy.WithOrigins(developmentCorsOrigins).AllowAnyMethod().AllowAnyHeader().AllowCredentials();
    });
  });
}

// Dependency Injection
builder.Services.AddSingleton(TimeProvider.System);
builder.Services.AddSingleton<EntityUpdateInterceptor>();
builder.Services.AddDbContext<KelvinContext>(
  (serviceProvider, options) =>
    options
      .UseSqlite(KelvinContext.ResolveSqliteConnectionString(builder.Configuration))
      .AddInterceptors(serviceProvider.GetRequiredService<EntityUpdateInterceptor>())
);
builder.Services.AddSingleton<IDispatcher, Dispatcher>();
builder.Services.AddHttpClient("OpenMeteoGeoCoding", client => client.BaseAddress = new Uri("https://geocoding-api.open-meteo.com/v1/"));
builder.Services.AddHttpClient("OpenMeteoWeather", client => client.BaseAddress = new Uri("https://api.open-meteo.com/v1/"));
builder.Services.AddSingleton<IWeatherApi, OpenMeteoWeatherApi>();
builder.Services.AddSingleton<IGeoCodingApi, OpenMeteoGeoCodingApi>();
builder.Services.AddSingleton<IRelayController, RelayController>();
builder.Services.AddHostedService<ControlService>();
builder.Services.AddHostedService<GatewayService>();
builder.Services.AddHostedService<SensingService>();
builder.Services.AddHostedService<ThermostatService>();
builder.Services.AddHostedService<WeatherRefreshService>();
builder.Services.AddHostedService<TruncationService>();
builder.Services.AddSingleton<IFanArbiter, FanArbiter>();

// Hosted services that are also event handlers must be resolved as singletons
// A scoped factory registration makes the publish scope dispose the instance, which cancels BackgroundService's stopping token and ends ExecuteAsync.
builder.Services.AddSingleton<RecirculationService>();
builder.Services.AddHostedService(sp => sp.GetRequiredService<RecirculationService>());
builder.Services.AddSingleton<IEventHandler<ControlStateChangedEvent>>(sp => sp.GetRequiredService<RecirculationService>());
builder.Services.AddSingleton<BalancingService>();
builder.Services.AddHostedService(sp => sp.GetRequiredService<BalancingService>());
builder.Services.AddSingleton<IEventHandler<ControlStateChangedEvent>>(sp => sp.GetRequiredService<BalancingService>());
builder.Services.AddSingleton<DeviceIntegrationService>();
builder.Services.AddHostedService(sp => sp.GetRequiredService<DeviceIntegrationService>());
builder.Services.AddSingleton<IEventHandler<ControlStateChangedEvent>>(sp => sp.GetRequiredService<DeviceIntegrationService>());
builder.Services.AddSingleton<IEventHandler<DeviceChangedEvent>>(sp => sp.GetRequiredService<DeviceIntegrationService>());
builder.Services.AddSingleton<IEventHandler<DeviceDeletedEvent>>(sp => sp.GetRequiredService<DeviceIntegrationService>());
builder
  .Services.AddSignalR()
  .AddJsonProtocol(options =>
  {
    options.PayloadSerializerOptions.DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull;
    options.PayloadSerializerOptions.Converters.Add(new JsonStringEnumConverter());
    options.PayloadSerializerOptions.WriteIndented = false;
  });
builder.Services.Configure<JsonOptions>(options =>
{
  options.SerializerOptions.DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull;
  options.SerializerOptions.Converters.Add(new JsonStringEnumConverter());
  options.SerializerOptions.WriteIndented = false;
});
builder.Services.RegisterDependencies();

var app = builder.Build();

using (var scope = app.Services.CreateScope())
{
  var context = scope.ServiceProvider.GetRequiredService<KelvinContext>();
  await KelvinContext.BaselineExistingDatabaseAsync(context);
  await context.Database.MigrateAsync();
}

// Runs before the hosted services start so it can't dismiss anything they raise.
await app.Services.GetRequiredService<IDispatcher>().DispatchAsync(new DismissAllNotificationsRequest());

// Configure the HTTP request pipeline.
if (app.Environment.IsDevelopment())
{
  app.MapOpenApi();
  app.UseCors(DevelopmentCorsPolicy);
}

if (!app.Environment.IsDevelopment())
{
  app.UseHttpsRedirection();
}

app.UseDefaultFiles();
app.UseStaticFiles();

app.MapEndpoints();
app.MapFallbackToFile("index.html");

app.Run();
