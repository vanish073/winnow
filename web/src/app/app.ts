import { ChangeDetectionStrategy, Component, inject } from '@angular/core';
import { RouterLink, RouterLinkActive, RouterOutlet } from '@angular/router';
import { CLIP_SOURCE } from './core/source';
import { ThemeMode, ThemeService } from './core/theme';

@Component({
  selector: 'wn-root',
  imports: [RouterOutlet, RouterLink, RouterLinkActive],
  changeDetection: ChangeDetectionStrategy.OnPush,
  templateUrl: './app.html',
})
export class App {
  protected readonly theme = inject(ThemeService);
  protected readonly source = inject(CLIP_SOURCE);
  protected readonly modes: { value: ThemeMode; label: string }[] = [
    { value: 'system', label: 'System' },
    { value: 'light', label: 'Light' },
    { value: 'dark', label: 'Dark' },
  ];
  protected readonly links = [
    { path: '/', label: 'Overview', icon: 'home' },
    { path: '/inbox', label: 'Inbox', icon: 'inbox' },
    { path: '/search', label: 'Search', icon: 'search' },
    { path: '/eval', label: 'Evaluation', icon: 'chart' },
  ] as const;
}
