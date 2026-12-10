import { Routes } from '@angular/router';

export const routes: Routes = [
  { path: '', loadComponent: () => import('./inbox/inbox').then((m) => m.Inbox), title: 'Inbox · Winnow' },
  { path: 'search', loadComponent: () => import('./search/search-page').then((m) => m.SearchPage), title: 'Search · Winnow' },
  { path: 'eval', loadComponent: () => import('./eval/eval-page').then((m) => m.EvalPage), title: 'Evaluation · Winnow' },
  { path: 'clips/:id', loadComponent: () => import('./clip/clip-page').then((m) => m.ClipPage), title: 'Clip · Winnow' },
  { path: '**', redirectTo: '' },
];
