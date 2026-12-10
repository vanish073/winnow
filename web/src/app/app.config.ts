import { ApplicationConfig, inject, Injectable, provideAppInitializer, provideBrowserGlobalErrorListeners } from '@angular/core';
import { provideRouter, withComponentInputBinding } from '@angular/router';
import { routes } from './app.routes';
import { chooseSource, CLIP_SOURCE, ClipSource } from './core/source';

/** Holds the source chosen at startup: the API, a snapshot, or the demo (docs/SEARCH.md section 6). */
@Injectable({ providedIn: 'root' })
export class SourceChoice {
  source?: ClipSource;
}

export const appConfig: ApplicationConfig = {
  providers: [
    provideBrowserGlobalErrorListeners(),
    provideRouter(routes, withComponentInputBinding()),
    provideAppInitializer(async () => {
      inject(SourceChoice).source = await chooseSource();
    }),
    { provide: CLIP_SOURCE, useFactory: () => inject(SourceChoice).source! },
  ],
};
