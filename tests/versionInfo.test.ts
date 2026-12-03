import { describe, expect, test } from 'bun:test';
import { chmodSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';

import { demoStatus } from '../scripts/demo-daemon';
import { helperVersion, runHelperVersion } from '../src/daemon/versionInfo';

// The app's About & help card compares the daemon's and the helper's versions with its own (#96)
describe('the versions the daemon reports (#96)', () => {
    test('helperVersion: no helper, a version line, a failed run, an older helper that prints its usage', () => {
        expect(helperVersion(null)).toBeNull();
        expect(helperVersion('/h', () => 'protondrive-vfs 0.1.5\n')).toBe('0.1.5');
        expect(helperVersion('/h', () => null)).toBeNull();
        expect(helperVersion('/h', () => 'usage: protondrive-vfs --mountpoint <dir> --backing <dir> --socket <path>\n')).toBeNull();
    });

    function script(body: string): { file: string; done: () => void } {
        const dir = mkdtempSync(path.join(tmpdir(), 'helper-version-'));
        const file = path.join(dir, 'protondrive-vfs');
        writeFileSync(file, `#!/bin/sh\n${body}\n`);
        chmodSync(file, 0o755);
        return { file, done: () => rmSync(dir, { recursive: true, force: true }) };
    }

    test('runHelperVersion runs the helper with --version and keeps its output only when it exits 0', () => {
        const ok = script('[ "$1" = --version ] && echo "protondrive-vfs 9.9.9"');
        const fails = script('echo "protondrive-vfs: unknown argument" >&2; exit 2');
        try {
            expect(runHelperVersion(ok.file)).toBe('protondrive-vfs 9.9.9\n');
            expect(runHelperVersion(fails.file)).toBeNull();
            expect(runHelperVersion('/nonexistent/protondrive-vfs')).toBeNull();
        } finally {
            ok.done();
            fails.done();
        }
    });

    test('a helper that hangs is given up on after the timeout', () => {
        const hangs = script('sleep 5');
        try {
            const started = Date.now();
            expect(runHelperVersion(hangs.file, 300)).toBeNull();
            expect(Date.now() - started).toBeLessThan(2000);
        } finally {
            hangs.done();
        }
    });

    test("the demo daemon's status has the versions and the log folder, all matching", () => {
        const status = demoStatus(Date.now()) as Record<string, unknown>;
        expect(typeof status.version).toBe('string');
        expect(status.helperVersion).toBe(status.version);
        expect(typeof status.logDir).toBe('string');
        expect(String(status.logDir)).toStartWith('/home/user/');
    });
});
