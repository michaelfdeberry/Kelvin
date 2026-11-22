import '../sensor-settings/sensor-settings.js';
import '../../../shared/temperature/temperature.js';

import { consume } from '@lit/context';
import { html, LitElement, nothing, TemplateResult } from 'lit';
import { customElement, property, query } from 'lit/decorators.js';
import { classMap } from 'lit/directives/class-map.js';
import { when } from 'lit/directives/when.js';

import sensorCardStyles from './sensor-card.styles.js';
import { sensorsContext, environmentReadingsContext } from '../../../../contexts/sensors-context.js';
import { Sensor, EnvironmentReading, SensorReading } from '../../../../models/sensors.js';
import sharedStyles from '../../../../shared.styles.js';
import { SensorSettings } from '../sensor-settings/sensor-settings.js';

const ONE_MINUTE_IN_MS = 60 * 1000;
// The sensor will be considered offline after it hasn't checked in for 5 minutes.
// Adding a 1 minuted buffer for clock drift to prevent flashes of offline status.
const SENSOR_TIMEOUT_MS = 6 * ONE_MINUTE_IN_MS;

// track page load time to check offline status, kind of a hack, but this prevents
// the sensors from appearing offline immediately after page load.
const START_TIME = Date.now();

@customElement('app-sensor-card')
export class SensorCard extends LitElement {
  static override styles = [sharedStyles, sensorCardStyles];

  @consume({ context: sensorsContext, subscribe: true })
  sensors!: Sensor[];

  @consume({ context: environmentReadingsContext, subscribe: true })
  environmentReading!: EnvironmentReading;

  @query('app-sensor-settings')
  private sensorEditor?: SensorSettings;

  @property({ type: String })
  sensorId = '';

  get sensor(): Sensor | undefined {
    return this.sensors.find(sensor => sensor.id === this.sensorId);
  }

  get reading(): SensorReading | undefined {
    return this.environmentReading?.areas?.[this.sensorId];
  }

  private renderReading(label: TemplateResult | string, value: number | undefined, unit: string, digits?: number): TemplateResult {
    return html`
      <div class="sensor-card__reading">
        <span class="sensor-card__reading-label">${label}</span>
        <span class="sensor-card__reading-value number">
          ${when(
            value !== undefined && value !== null,
            () => html`${digits === undefined ? value : value?.toFixed(digits)}<span class="unit">${unit}</span>`,
            () => '--',
          )}
        </span>
      </div>
    `;
  }

  private renderReadings(isUnconfigured: boolean): TemplateResult | typeof nothing {
    if (isUnconfigured) return nothing;

    return html`
      <div class="sensor-card__readings">
        ${when(this.sensor?.hasHumiditySensor, () => this.renderReading('Humidity', this.reading?.humidityPercentage, '%', 1))}
        ${when(this.sensor?.hasCO2Sensor, () => this.renderReading(html`CO<sub>2</sub>`, this.reading?.cO2LevelPpm, 'ppm'))}
      </div>
    `;
  }

  private renderCardContent(isUnconfigured = false): TemplateResult | typeof nothing {
    if (!this.sensor) return nothing;

    return html`
      <div class="sensor-card__header">
        <div class="sensor-card__title">
          ${when(
            isUnconfigured,
            () => 'Tap to Configure',
            () => this.sensor?.name ?? this.sensor?.macAddress ?? 'Unknown Sensor',
          )}
        </div>
        ${isUnconfigured ? html`<div class="badge badge--info">NEW SENSOR</div>` : this.renderBadges()}
      </div>
      <div class="sensor-card__body">
        <div class="sensor-card__value">
          ${when(
            !!this.reading?.temperatureC,
            () => html`
              <app-temperature
                .temperature=${this.reading?.temperatureC}
                show-unit
              ></app-temperature>
            `,
            () => html`<span class="sensor-card__no-value">--</span>`,
          )}
        </div>
        ${this.renderReadings(isUnconfigured)}
      </div>
    `;
  }

  private isBatteryLow(): boolean {
    if (!this.sensor) return false;
    if (!this.sensor?.hasBattery) return false;
    if (this.reading?.batteryLevelPercentage === undefined) return false;
    if (this.reading?.batteryLevelPercentage === null) return false;
    if (this.reading?.batteryLevelPercentage >= 25) return false;
    return true;
  }

  private isOffline(): boolean {
    // add a 1 minute buffer to account for clock drift, otherwise sensors will flash offline every now and then
    const timeout = SENSOR_TIMEOUT_MS;
    if (!this.reading?.createdAt) {
      // if there hasn't been an update in the last ~5 minutes since page load, consider the sensor offline
      return START_TIME + timeout < Date.now();
    }

    const lastUpdate = new Date(this.reading.createdAt);
    const isOffline = new Date().getTime() - lastUpdate.getTime() > timeout;
    return isOffline;
  }

  private renderBadges(): TemplateResult | typeof nothing {
    if (this.isOffline()) {
      return html`<div class="badge badge--danger">OFFLINE</div>`;
    }

    if (this.isBatteryLow()) {
      const batteryLevel = this.reading?.batteryLevelPercentage ?? 0;
      return html`<div class="badge badge--warning">LOW BATTERY (${batteryLevel}%)</div>`;
    }

    return nothing;
  }

  override render() {
    const isOffline = this.isOffline();
    const isUnconfigured = !!this.sensor && !this.sensor?.name;

    return when(
      isUnconfigured,
      () => html`
        <app-sensor-settings .sensorId=${this.sensorId}></app-sensor-settings>
        <button
          class="${classMap({
            'sensor-card': true,
            'sensor-card--unconfigured': isUnconfigured,
          })}"
          @click=${() => this.sensorEditor?.open()}
        >
          ${this.renderCardContent(isUnconfigured)}
        </button>
      `,
      () => html`
        <div
          class="${classMap({
            'sensor-card': true,
            'sensor-card--offline': isOffline,
          })}"
        >
          ${this.renderCardContent(isUnconfigured)}
        </div>
      `,
    );
  }
}

declare global {
  // eslint-disable-next-line @typescript-eslint/consistent-type-definitions -- declaration merging requires interface
  interface HTMLElementTagNameMap {
    'app-sensor-card': SensorCard;
  }
}
