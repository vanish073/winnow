import { defineConfig, devices } from '@playwright/test';

// Build first (`npm run build`); the gate's fixture is made by eval/winnow_eval/sync_fixture.py.
export default defineConfig({
  testDir: 'e2e',
  timeout: 15 * 60_000,
  fullyParallel: false,
  workers: 1,
  reporter: [['list']],
  use: {
    baseURL: 'http://127.0.0.1:4300',
    ...devices['Desktop Chrome'],
    viewport: { width: 1920, height: 1200 },
    deviceScaleFactor: 1,
  },
  webServer: {
    command: 'node e2e/serve.mjs',
    url: 'http://127.0.0.1:4300/',
    reuseExistingServer: false,
  },
});
