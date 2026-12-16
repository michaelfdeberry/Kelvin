import { css } from 'lit';

const sensorCardStyles = css`
  :host {
    display: block;
  }

  button {
    all: unset;
  }

  .sensor-card {
    display: flex;
    flex-direction: column;
    width: 100%;
    padding: 0.75rem 1rem 1rem;
    background: var(--bg-panel);
    border: 1px solid var(--border-subtle);
    border-radius: var(--border-radius);
    box-shadow: 0 14px 34px var(--shadow-color);
    color: inherit;
    text-align: left;
  }

  .sensor-card__header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 0.75rem;
    min-height: 1.5rem;
  }

  .sensor-card__title {
    min-width: 0;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    color: var(--text-muted);
    font-size: 1rem;
  }

  .sensor-card__body {
    display: flex;
    flex-wrap: wrap;
    align-items: flex-end;
    justify-content: space-between;
    gap: 0.5rem 1.5rem;
    margin-top: 0.75rem;
  }

  .sensor-card__value {
    font-size: 2.25rem;
    line-height: 1.2;
  }

  .sensor-card__readings {
    display: flex;
    gap: 1.25rem;
    padding-bottom: 0.25rem;
  }

  .sensor-card__reading {
    display: flex;
    flex-direction: column;
    align-items: flex-start;
    gap: 0.25rem;
  }

  .sensor-card__reading-label {
    color: var(--text-muted);
    font-size: 0.8rem;
    line-height: 1.2;

    sub {
      line-height: 0;
    }
  }

  .sensor-card__reading-value {
    font-size: 1.1rem;
    line-height: 1.2;

    .unit {
      color: var(--text-muted);
      font-size: 0.7em;
    }
  }

  .sensor-card--offline .sensor-card__value {
    color: var(--text-muted);
  }

  .sensor-card--unconfigured {
    cursor: pointer;
    transition: background-color 0.2s ease;
  }

  .sensor-card--unconfigured:hover {
    background-color: var(--accent-info-overlay);
  }

  /* Only the badge pulses to draw attention to the card's state */
  .badge {
    flex: 0 0 auto;
    --badge-pulse-start: var(--accent-heat-pulse);
    --badge-pulse-end: var(--accent-heat-pulse-fade);
    animation: pulse-glow 2.5s infinite;
  }

  .badge--danger {
    --badge-pulse-start: var(--accent-danger-pulse);
    --badge-pulse-end: var(--accent-danger-pulse-fade);
  }

  .badge--info {
    --badge-pulse-start: var(--accent-info-pulse);
    --badge-pulse-end: var(--accent-info-pulse-fade);
  }

  :host-context([kiosk]) {
    .sensor-card {
      padding: 1.25rem 2rem 1.5rem;
    }

    .sensor-card__title {
      font-size: 1.25rem;
    }

    .sensor-card__body {
      margin-top: 1rem;
    }

    .sensor-card__value {
      font-size: 3.5rem;
    }

    .sensor-card__reading-label {
      font-size: 1rem;
    }

    .sensor-card__reading-value {
      font-size: 1.5rem;
    }
  }

  @keyframes pulse-glow {
    0% {
      box-shadow: 0 0 0 0 var(--badge-pulse-start);
    }
    70% {
      box-shadow: 0 0 0 8px var(--badge-pulse-end);
    }
    100% {
      box-shadow: 0 0 0 0 var(--badge-pulse-end);
    }
  }

  @media (prefers-reduced-motion: reduce) {
    .badge {
      animation: none;
    }
  }
`;

export default sensorCardStyles;
