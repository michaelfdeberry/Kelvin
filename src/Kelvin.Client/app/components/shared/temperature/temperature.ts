import { consume } from '@lit/context';
import { css, html, LitElement, nothing } from 'lit';
import { customElement, property } from 'lit/decorators.js';
import { when } from 'lit/directives/when.js';

import { preferencesContext } from '../../../contexts/preferences-context';
import { Preferences } from '../../../models/preferences';
import { getPreferredUnit, presentAsPreferredUnit } from '../../../services/utilities';
import sharedStyles from '../../../shared.styles';

@customElement('app-temperature')
export class Temperature extends LitElement {
  static override styles = [
    sharedStyles,
    css`
      :host {
        display: inline-flex;
        align-items: flex-end;
      }

      .value {
        color: var(--value-color, inherit);
        font-size: inherit;
      }

      .unit {
        color: var(--unit-color, var(--value-color, var(--text-muted)));
        font-size: 0.95em;
      }
    `,
  ];

  @consume({ context: preferencesContext, subscribe: true })
  preferences!: Preferences;

  @property({ type: Number }) temperature?: number;
  @property({ type: Boolean, attribute: 'show-unit' }) showUnit: boolean = false;

  override render() {
    if (this.temperature === undefined) return nothing;
    if (this.temperature === null) return nothing;

    const temp = presentAsPreferredUnit(this.preferences.temperatureUnit, this.temperature, 1);
    return html`
      <span class="value number">${temp}</span>
      ${when(
        this.showUnit,
        () => html`<span class="unit">${getPreferredUnit(this.preferences.temperatureUnit)}</span>`,
        () => html`°`,
      )}
    `;
  }
}

declare global {
  // eslint-disable-next-line @typescript-eslint/consistent-type-definitions -- declaration merging requires interface
  interface HTMLElementTagNameMap {
    'app-temperature': Temperature;
  }
}
