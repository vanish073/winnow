import { describe, expect, it } from 'vitest';
import { closingText, factsList, sourceLabel } from './report';

const report = {
  sentences: [{ text: 'Vehicle v1, drive d1.', source: 'clip', facts: { vehicle: 'v1', drive: 'd1' } }],
  markdown:
    '# Incident report\n\n- Vehicle v1, drive d1.\n\nThis report only restates what the edge and the cloud verifier recorded. It makes no finding of cause or fault.\n',
};

describe('report rendering', () => {
  it('lists facts sorted by key, with readable keys', () => {
    expect(factsList({ t_start: '1.0', class: 'car', peak: '0.80' })).toEqual(['class: car', 'peak: 0.80', 't start: 1.0']);
    expect(factsList({ illustrative: true })).toEqual(['illustrative: true']);
  });

  it('names every source kind the server writes', () => {
    expect(sourceLabel('clip')).toBe('clip record');
    expect(sourceLabel('event:0')).toBe('risk event 1');
    expect(sourceLabel('track:12')).toBe('track 12');
    expect(sourceLabel('verification')).toBe('cloud verifier');
    expect(sourceLabel('alert:7')).toBe('alert 7');
  });

  it('takes the closing line from the markdown, and nothing when it is missing', () => {
    expect(closingText(report)).toMatch(/no finding of cause or fault\.$/);
    expect(closingText({ ...report, markdown: '# Incident report\n\n- One.\n' })).toBe('');
  });
});
