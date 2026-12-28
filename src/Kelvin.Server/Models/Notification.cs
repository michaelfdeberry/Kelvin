namespace Kelvin.Server.Models;

public enum NotificationType
{
  Information,
  Warning,
  Success,
  Error,
}

public class Notification : Entity
{
  public const int DefaultDurationMs = 5000;

  public const int ExtendedDurationMs = 30000;

  public required string Message { get; set; }
  public NotificationType Type { get; set; }
  public bool Dismissible { get; set; }
  public string? Heading { get; set; }
  public bool? Banner { get; set; }
  public int? Duration { get; set; }
}
