using Microsoft.EntityFrameworkCore.Migrations;

#nullable disable

namespace Kelvin.Server.Data.Migrations
{
    /// <inheritdoc />
    public partial class RemoveGatewayTimingSettings : Migration
    {
        /// <inheritdoc />
        protected override void Up(MigrationBuilder migrationBuilder)
        {
            migrationBuilder.DropColumn(
                name: "MinimumOffDurationMinutes",
                table: "Gateways");

            migrationBuilder.DropColumn(
                name: "MinimumOnDurationMinutes",
                table: "Gateways");
        }

        /// <inheritdoc />
        protected override void Down(MigrationBuilder migrationBuilder)
        {
            migrationBuilder.AddColumn<int>(
                name: "MinimumOffDurationMinutes",
                table: "Gateways",
                type: "INTEGER",
                nullable: true);

            migrationBuilder.AddColumn<int>(
                name: "MinimumOnDurationMinutes",
                table: "Gateways",
                type: "INTEGER",
                nullable: true);
        }
    }
}
