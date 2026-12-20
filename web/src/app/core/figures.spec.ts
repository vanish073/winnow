import { describe, expect, it } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { homeFigures } from './figures';

describe('homeFigures', () => {
  const run = JSON.parse(readFileSync(resolve(process.cwd(), 'public/eval-data/nexar-test.json'), 'utf8'));
  it('reads each method at 5% and 10% of bytes from the committed result', () => {
    const f = homeFigures(run)!;
    expect(f.videos).toBe(run.meta.videos);
    expect(f.events).toBe(run.meta.events);
    expect(f.at5.winnow).toBe(run.methods.winnow.summary['recall@0.05']);
    expect(f.at10.frameDiff).toBe(run.methods.frame_diff.summary['recall@0.1']);
    expect(f.at10.random).toBe(run.methods.random.summary['recall@0.1']);
  });
  it('shows nothing rather than a partial result', () => {
    const broken = structuredClone(run);
    delete broken.methods.random;
    expect(homeFigures(broken)).toBeNull();
  });
});
