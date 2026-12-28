namespace Kelvin.Server.Models;

public enum TemperatureUnit
{
  Celsius = 0,
  Fahrenheit = 1,
}

public enum TimeFormat
{
  Hour24 = 0,
  Hour12 = 1,
}

public class Preferences : Entity
{
  public TemperatureUnit TemperatureUnit { get; set; }

  public TimeFormat TimeFormat { get; set; }

  public long? LocationId { get; set; }

  public string? LocationName { get; set; }

  public static string GetDisplayTemperature(float temp, TemperatureUnit unit)
  {
    if (unit == TemperatureUnit.Celsius)
      return $"{temp:0.#}°C";

    // convert to F if needed
    return $"{temp * 9 / 5 + 32:0.#}°F";
  }

  public static string GetDisplayTemperatureOffset(float temp, TemperatureUnit unit)
  {
    if (unit == TemperatureUnit.Celsius)
      return $"{temp:0.#}°C";

    // convert to F if needed
    return $"{temp * 9 / 5:0.#}°F";
  }
}
