import { ApplicationConfig, inject, Injectable, provideAppInitializer, provideBrowserGlobalErrorListeners } from '@angular/core';
import { provideRouter, withComponentInputBinding, withNavigationErrorHandler } from '@angular/router';
import { routes } from './app.routes';
import { chooseSource, CLIP_SOURCE, ClipSource } from './core/source';
import { isChunkLoadError, reloadOnce } from './core/stale';

/** Holds the source chosen at startup: the API, a snapshot, or the demo (docs/SEARCH.md section 6). */
@Injectable({ providedIn: 'root' })
export class SourceChoice {
  source?: ClipSource;
}

export const appConfig: ApplicationConfig = {
  providers: [
    provideBrowserGlobalErrorListeners(),
    provideRouter(
      routes,
      withComponentInputBinding(),
      // A page whose code is gone after a deploy opens by a full load (docs/DASHBOARD.md section 7.6).
      withNavigationErrorHandler((e) => {
        if (isChunkLoadError(e.error)) reloadOnce(e.url, sessionStorage, (u) => location.assign(u));
      }),
    ),
    provideAppInitializer(async () => {
      inject(SourceChoice).source = await chooseSource();
    }),
    { provide: CLIP_SOURCE, useFactory: () => inject(SourceChoice).source! },
  ],
};
