import '../alert/alert.js';

import { html, LitElement, render } from 'lit';
import { customElement, query } from 'lit/decorators.js';

import toasterStyles from './toaster.styles';
import { events } from '../../../events.js';
import resources from '../../../services/api-resources.js';
import { apiDelete } from '../../../services/api.js';
import sharedStyles from '../../../shared.styles.js';

import type { ServerToastDetail, ToastDetail } from '../../../models/toast-detail.js';

type ToastEventDetail = ToastDetail & { id?: string };

@customElement('app-toaster')
export class Toaster extends LitElement {
  static override styles = [sharedStyles, toasterStyles];

  @query('.toaster')
  private toasterContainer!: HTMLDivElement;

  private serverAlerts() {
    return this.toasterContainer.querySelectorAll<HTMLElementTagNameMap['app-alert']>('app-alert[data-notification-id]');
  }

  private readonly renderToast = (event: Event): void => {
    const { detail } = event as CustomEvent<ToastEventDetail>;
    if (detail.id && Array.from(this.serverAlerts()).some(alert => alert.dataset.notificationId === detail.id)) {
      return;
    }

    this.appendToast(detail);
  };

  private appendToast(detail: ToastEventDetail): void {
    const alert = document.createElement('app-alert');
    alert.heading = detail.heading ?? '';
    alert.type = detail.type;
    alert.dismissible = detail.dismissible ?? false;

    render(detail.message, alert);

    if (detail.duration && detail.duration > 0) {
      setTimeout(() => {
        if (alert.parentElement === this.toasterContainer) alert.dismiss();
      }, detail.duration);
    }

    const notificationId = detail.id;
    if (notificationId) {
      alert.dataset.notificationId = notificationId;
      alert.addEventListener(events.alertDismissed, async () => {
        await apiDelete<void>(resources.notifications.dismissNotification, { routeParams: { id: notificationId } });
      });
    }

    this.toasterContainer.appendChild(alert);
  }

  private readonly clearToast = (event: Event): void => {
    const { detail: notificationId } = event as CustomEvent<string>;
    for (const alert of this.serverAlerts()) {
      if (alert.dataset.notificationId === notificationId) alert.remove();
    }
  };

  private readonly syncToasts = (event: Event): void => {
    const { detail } = event as CustomEvent<ServerToastDetail[]>;
    const missing = new Map(detail.map(toast => [toast.id, toast]));
    for (const alert of this.serverAlerts()) {
      const id = alert.dataset.notificationId;
      if (id === undefined || !missing.delete(id)) {
        alert.remove();
      }
    }
    for (const toast of missing.values()) {
      this.appendToast(toast);
    }
  };

  override connectedCallback() {
    super.connectedCallback();

    document.addEventListener(events.toast, this.renderToast, { capture: true });
    document.addEventListener(events.clearToast, this.clearToast, { capture: true });
    document.addEventListener(events.toastSnapshot, this.syncToasts, { capture: true });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    document.removeEventListener(events.toast, this.renderToast, { capture: true });
    document.removeEventListener(events.clearToast, this.clearToast, { capture: true });
    document.removeEventListener(events.toastSnapshot, this.syncToasts, { capture: true });
  }

  override render() {
    return html`<div class="toaster"></div>`;
  }
}
