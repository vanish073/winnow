import { Routes } from '@angular/router';

export const routes: Routes = [
  { path: '', loadComponent: () => import('./inbox/inbox').then((m) => m.Inbox), title: 'Inbox · Winnow' },
  { path: 'clips/:id', loadComponent: () => import('./clip/clip-page').then((m) => m.ClipPage), title: 'Clip · Winnow' },
  { path: '**', redirectTo: '' },
];
