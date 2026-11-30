import { afterEach, describe, expect, spyOn, test } from 'bun:test';
import { mkdtempSync, rmSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';

import { startControlServer } from '../src/daemon/controlServer';
import { runAvailabilityCommand, runAvailabilityNotify, toMyFilesRelPath } from '../src/cli/availabilityCommands';
import type { AvailabilityAction, AvailabilityResult } from '../src/sync/syncEngine';

const SYNC = '/home/u/ProtonDrive';
const cleanups: Array<() => void | Promise<void>> = [];
afterEach(async () => {
    while (cleanups.length) await cleanups.pop()!();
});

describe('toMyFilesRelPath relative to the working directory', () => {
    const inDocs = `${SYNC}/Docs`;
    test('resolves against cwd when it is inside the sync folder', () => {
        expect(toMyFilesRelPath('.', SYNC, inDocs)).toBe('Docs');
        expect(toMyFilesRelPath('./', SYNC, inDocs)).toBe('Docs');
        expect(toMyFilesRelPath('file.txt', SYNC, inDocs)).toBe('Docs/file.txt');
        expect(toMyFilesRelPath('../Other', SYNC, inDocs)).toBe('Other');
    });

    test('refuses an escape from the sync folder', () => {
        expect(() => toMyFilesRelPath('..', SYNC, SYNC)).toThrow();
        expect(() => toMyFilesRelPath('../..', SYNC, inDocs)).toThrow();
    });

    test('refuses empty and dot targets that would mean the whole drive', () => {
        for (const cwd of ['/tmp', SYNC]) {
            for (const input of ['', '  ', '.', './']) {
                expect(() => toMyFilesRelPath(input, SYNC, cwd)).toThrow('to act on the whole drive, use /my-files');
            }
        }
        expect(() => toMyFilesRelPath('..', SYNC, inDocs)).toThrow();
    });

    test('the root can be named explicitly', () => {
        expect(toMyFilesRelPath('/my-files', SYNC, '/tmp')).toBe('');
        expect(toMyFilesRelPath(SYNC, SYNC, '/tmp')).toBe('');
        expect(toMyFilesRelPath(`${SYNC}/`, SYNC, inDocs)).toBe('');
    });

    test('outside the sync folder, relative input is My files relative', () => {
        expect(toMyFilesRelPath('a/b', SYNC, '/tmp')).toBe('a/b');
    });
});

describe('toMyFilesRelPath', () => {
    test('normalises the accepted forms', () => {
        expect(toMyFilesRelPath(`${SYNC}/a/b`, SYNC)).toBe('a/b');
        expect(toMyFilesRelPath('/my-files/a/b', SYNC)).toBe('a/b');
        expect(toMyFilesRelPath('a/b/', SYNC, '/tmp')).toBe('a/b');
        expect(toMyFilesRelPath(`${SYNC}/`, SYNC)).toBe('');
        expect(toMyFilesRelPath('/my-files', SYNC)).toBe('');
        expect(toMyFilesRelPath('a/../b', SYNC, '/tmp')).toBe('b');
    });

    test('refuses anything outside My files', () => {
        expect(() => toMyFilesRelPath('/etc/passwd', SYNC)).toThrow();
        expect(() => toMyFilesRelPath('../x', SYNC, '/tmp')).toThrow();
        expect(() => toMyFilesRelPath('a/../../x', SYNC, '/tmp')).toThrow();
        expect(() => toMyFilesRelPath(`${SYNC}/../x`, SYNC)).toThrow();
        expect(() => toMyFilesRelPath('/my-files/../etc', SYNC)).toThrow();
        expect(() => toMyFilesRelPath(`${SYNC}-evil/a`, SYNC)).toThrow();
    });
});

async function fakeDaemon(result: AvailabilityResult | Error) {
    const root = mkdtempSync(path.join(os.tmpdir(), 'pd-cli-'));
    cleanups.push(() => rmSync(root, { recursive: true, force: true }));
    const calls: Array<[string, AvailabilityAction]> = [];
    const engine = {
        async setAvailability(relPath: string, action: AvailabilityAction) {
            calls.push([relPath, action]);
            if (result instanceof Error) throw result;
            return result;
        },
        async availabilityOf(relPath: string) {
            if (relPath === 'typo.txt') throw new Error(`Not in Proton Drive: ${relPath}`);
            return 'pinned' as const;
        },
    };
    const socketPath = path.join(root, 'd', 'control.sock');
    const server = await startControlServer({ socketPath, engine: engine as never });
    cleanups.push(() => server.stop());
    return { socketPath, calls };
}

function capture() {
    const out: string[] = [];
    const err: string[] = [];
    const log = spyOn(console, 'log').mockImplementation((...a) => void out.push(a.join(' ')));
    const error = spyOn(console, 'error').mockImplementation((...a) => void err.push(a.join(' ')));
    cleanups.push(() => {
        log.mockRestore();
        error.mockRestore();
    });
    return { out, err };
}

describe('runAvailabilityCommand', () => {
    test('prints the refusal and exits 1', async () => {
        const { socketPath, calls } = await fakeDaemon({
            state: 'downloaded',
            kept: [],
            refused: "Can't hide Docs: Docs/x.tmp exists only on this computer",
        });
        const { err } = capture();
        const code = await runAvailabilityCommand('hide', `${SYNC}/Docs/`, SYNC, socketPath);
        expect(code).toBe(1);
        expect(calls).toEqual([['Docs', 'hide']]);
        expect(err.join('\n')).toContain("Can't hide Docs: Docs/x.tmp exists only on this computer");
    });

    test('prints the new state and kept items and exits 0', async () => {
        const { socketPath } = await fakeDaemon({ state: 'online-only', kept: ['Docs/a.txt'], refused: null });
        const { out } = capture();
        expect(await runAvailabilityCommand('free', 'Docs', SYNC, socketPath)).toBe(0);
        expect(out[0]).toContain('Docs');
        expect(out.join('\n')).toContain('online-only');
        expect(out.join('\n')).toContain('Docs/a.txt');
    });

    test('status reads the state', async () => {
        const { socketPath } = await fakeDaemon({ state: 'pinned', kept: [], refused: null });
        const { out } = capture();
        expect(await runAvailabilityCommand('status', 'Docs', SYNC, socketPath)).toBe(0);
        expect(out.join('\n')).toContain('pinned');
    });

    test('status of a path that is not in Proton Drive says so and exits 1', async () => {
        const { socketPath } = await fakeDaemon({ state: 'pinned', kept: [], refused: null });
        const { out, err } = capture();
        expect(await runAvailabilityCommand('status', 'typo.txt', SYNC, socketPath)).toBe(1);
        expect(err.join('\n')).toContain('Not in Proton Drive: typo.txt');
        expect(out.join('\n')).not.toContain('pinned');
    });

    test('exits 2 with the not-running message when there is no socket', async () => {
        const { err } = capture();
        const code = await runAvailabilityCommand('pin', 'Docs', SYNC, path.join(os.tmpdir(), 'pd-nonexistent', 'c.sock'));
        expect(code).toBe(2);
        expect(err.join('\n')).toContain(`The Proton Drive daemon isn't running; start it with "protondrive daemon".`);
    });

    test('a path outside My files exits 1 without contacting the daemon', async () => {
        const { err } = capture();
        const code = await runAvailabilityCommand('pin', '/etc/passwd', SYNC, '/nonexistent.sock');
        expect(code).toBe(1);
        expect(err.join('\n')).toContain('outside');
    });
});

describe('runAvailabilityNotify (--notify, for the file managers with no terminal, #553)', () => {
    function notes() {
        const list: Array<[string, string]> = [];
        return { list, notify: (title: string, body: string) => void list.push([title, body]) };
    }

    test('success says what was done to which items, one request per item, in order', async () => {
        const { socketPath, calls } = await fakeDaemon({ state: 'pinned', kept: [], refused: null });
        const { list, notify } = notes();
        const code = await runAvailabilityNotify('pin', [`${SYNC}/Docs/a.txt`, `${SYNC}/Docs/b.txt`], SYNC, notify, socketPath);
        expect(code).toBe(0);
        expect(calls).toEqual([['Docs/a.txt', 'pin'], ['Docs/b.txt', 'pin']]);
        expect(list).toEqual([['Always kept on this device', 'a.txt, b.txt']]);
    });

    test('free and hide have their own success words', async () => {
        for (const [action, title] of [['free', 'Freed up space'], ['hide', 'Hidden from this computer']] as const) {
            const { socketPath } = await fakeDaemon({ state: 'online-only', kept: [], refused: null });
            const { list, notify } = notes();
            expect(await runAvailabilityNotify(action, [`${SYNC}/x`], SYNC, notify, socketPath)).toBe(0);
            expect(list).toEqual([[title, 'x']]);
        }
    });

    test('a refused hide says why, as GNOME Files does, and is not reported as done', async () => {
        const reason = "Can't hide Docs: Docs/x.tmp exists only on this computer";
        const { socketPath } = await fakeDaemon({ state: 'downloaded', kept: [], refused: reason });
        const { list, notify } = notes();
        expect(await runAvailabilityNotify('hide', [`${SYNC}/Docs`], SYNC, notify, socketPath)).toBe(1);
        expect(list).toEqual([["Can't hide Docs", reason]]);
    });

    test('kept items are added up', async () => {
        const { socketPath } = await fakeDaemon({ state: 'downloaded', kept: ['x', 'y'], refused: null });
        const { list, notify } = notes();
        expect(await runAvailabilityNotify('free', [`${SYNC}/a`, `${SYNC}/b`], SYNC, notify, socketPath)).toBe(0);
        expect(list[0]).toEqual(['Kept 4 item(s) on this computer', "They aren't in Proton Drive yet."]);
    });

    test('a path outside the drive says Not in Proton Drive and never reaches the daemon', async () => {
        const { socketPath, calls } = await fakeDaemon({ state: 'pinned', kept: [], refused: null });
        const { list, notify } = notes();
        expect(await runAvailabilityNotify('pin', ['/home/u/Documents/a.txt'], SYNC, notify, socketPath)).toBe(1);
        expect(calls).toEqual([]);
        expect(list).toEqual([['Not in Proton Drive', "a.txt isn't in your Proton Drive folder"]]);
    });

    test('the drive folder itself and what the drive keeps for itself are never acted on', async () => {
        const { socketPath, calls } = await fakeDaemon({ state: 'pinned', kept: [], refused: null });
        const { list, notify } = notes();
        const code = await runAvailabilityNotify('hide', [SYNC, `${SYNC}/.Trash-1000`, `${SYNC}/ok.txt`], SYNC, notify, socketPath);
        expect(code).toBe(1);
        expect(calls).toEqual([['ok.txt', 'hide']]);
        expect(list.map(([t]) => t)).toEqual(['Not in Proton Drive', 'Hidden from this computer']);
    });

    test('a failure names the item and gives the daemon message', async () => {
        const { socketPath } = await fakeDaemon(new Error('Not in Proton Drive: Docs/a.txt'));
        const { list, notify } = notes();
        const code = await runAvailabilityNotify('pin', [`${SYNC}/Docs/a.txt`], SYNC, notify, socketPath);
        expect(code).toBe(1);
        expect(list).toEqual([["Proton Drive couldn't change a.txt", 'Not in Proton Drive: Docs/a.txt']]);
    });

    test('with the daemon not running (no sync folder known) it says so once', async () => {
        const { list, notify } = notes();
        expect(await runAvailabilityNotify('pin', [`${SYNC}/a`, `${SYNC}/b`], null, notify)).toBe(2);
        expect(list).toEqual([["Proton Drive isn't running", 'Start Proton Drive, then try again.']]);
    });

    test('with no control socket it says the daemon is not running once, and tries no more items', async () => {
        const { list, notify } = notes();
        const code = await runAvailabilityNotify('pin', [`${SYNC}/a`, `${SYNC}/b`], SYNC, notify, path.join(os.tmpdir(), 'pd-nonexistent', 'c.sock'));
        expect(code).toBe(2);
        expect(list).toEqual([["Proton Drive isn't running", 'Start Proton Drive, then try again.']]);
    });
});
