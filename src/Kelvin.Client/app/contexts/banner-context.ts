import { createContext } from '@lit/context';

import type { ServerToastDetail } from '../models/toast-detail';

export type BannerContext = ServerToastDetail | undefined;

export const bannerContext = createContext<BannerContext>('banner');

export const defaultBanner: BannerContext = undefined;
