import { test } from 'node:test';
import assert from 'node:assert/strict';
import { parseReport } from './index.js';

test('accepts a report', () => {
  const r = parseReport(JSON.stringify({ device: 'leaf-logger', fw: '1', gps: { sats: 3 } }));
  assert.equal(r.gps.sats, 3);
});
test('rejects bad input', () => {
  for (const b of ['', 'x', '[]', '{}', JSON.stringify({ device: 'Bad Name' }), 'x'.repeat(20000)])
    assert.throws(() => parseReport(b));
});
