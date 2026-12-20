import { inject } from '@angular/core';
import { ActivatedRouteSnapshot, Router, Routes } from '@angular/router';

/** Links to the inbox from before S18 were `/?filter=…`: send them to `/inbox` with their query
 * (docs/BUGS.md #95). The home page itself takes no query. */
export function oldInboxLink(route: ActivatedRouteSnapshot) {
  return 'filter' in route.queryParams ? inject(Router).createUrlTree(['/inbox'], { queryParams: route.queryParams }) : true;
}

export const routes: Routes = [
  { path: '', pathMatch: 'full', canActivate: [oldInboxLink], loadComponent: () => import('./home/home').then((m) => m.Home), title: 'Winnow' },
  { path: 'inbox', loadComponent: () => import('./inbox/inbox').then((m) => m.Inbox), title: 'Inbox · Winnow' },
  { path: 'search', loadComponent: () => import('./search/search-page').then((m) => m.SearchPage), title: 'Search · Winnow' },
  { path: 'eval', loadComponent: () => import('./eval/eval-page').then((m) => m.EvalPage), title: 'Evaluation · Winnow' },
  { path: 'clips/:id', loadComponent: () => import('./clip/clip-page').then((m) => m.ClipPage), title: 'Clip · Winnow' },
  { path: '**', redirectTo: '' },
];
