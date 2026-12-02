import { afterAll, describe, expect, test } from 'bun:test';
import { spawnSync } from 'node:child_process';
import { mkdirSync, mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';

// Signed releases (#523): the release key is pinned, sign-release.sh signs, check-signatures.sh checks. The tests use
// throwaway keys in temporary GNUPGHOMEs, never the owner's keyring.
const root = path.join(import.meta.dir, '..');
const read = (file: string): string => readFileSync(path.join(root, file), 'utf8');
const RELEASE_KEY_FINGERPRINT = '59BA0BB7EB1BD6632452ED71610BDB6148EE6FA2';
const KEY_FILE = 'kosidhar-protondrive-release-key.asc';

const tempDirs: string[] = [];
const gnupgHomes: string[] = [];
function tempDir(prefix: string): string {
    const dir = mkdtempSync(path.join(tmpdir(), prefix));
    tempDirs.push(dir);
    return dir;
}
function newGnupgHome(): string {
    const home = path.join(tempDir('pd-gpg-'), 'gnupg');
    mkdirSync(home, { mode: 0o700 });
    gnupgHomes.push(home);
    return home;
}
afterAll(() => {
    for (const home of gnupgHomes) spawnSync('gpgconf', ['--kill', 'all'], { env: { ...process.env, GNUPGHOME: home } });
    for (const dir of tempDirs) rmSync(dir, { recursive: true, force: true });
});

function gpg(home: string, args: string[]): { status: number | null; stdout: string; stderr: string } {
    const r = spawnSync('gpg', ['--homedir', home, ...args], { encoding: 'utf8' });
    return { status: r.status, stdout: r.stdout, stderr: r.stderr };
}

// A passphrase-less ed25519 key in GNUPGHOME; with signingSubkey, the primary key only certifies and a subkey signs.
// Returns the primary key's fingerprint.
export function makeKey(gnupgHome: string, opts: { signingSubkey?: boolean } = {}): string {
    const quiet = ['--batch', '--pinentry-mode', 'loopback', '--passphrase', ''];
    const uid = `Test release key ${Math.random().toString(36).slice(2)}`;
    const made = gpg(gnupgHome, [...quiet, '--quick-gen-key', uid, 'ed25519', opts.signingSubkey ? 'cert' : 'sign', 'never']);
    if (made.status !== 0) throw new Error(`gpg --quick-gen-key failed: ${made.stderr}`);
    const listed = gpg(gnupgHome, ['--with-colons', '--list-secret-keys', uid]).stdout.split('\n');
    const fpr = listed[listed.findIndex((l) => l.startsWith('sec:')) + 1].split(':')[9];
    if (opts.signingSubkey) {
        const sub = gpg(gnupgHome, [...quiet, '--quick-add-key', fpr, 'ed25519', 'sign', 'never']);
        if (sub.status !== 0) throw new Error(`gpg --quick-add-key failed: ${sub.stderr}`);
    }
    return fpr;
}

// The primary keys' fingerprints in an armored key file, read without importing it anywhere that matters
function keyFingerprintOf(ascPath: string): string[] {
    const lines = gpg(newGnupgHome(), ['--with-colons', '--show-keys', ascPath]).stdout.split('\n');
    return lines.flatMap((line, i) => (line.startsWith('pub:') && lines[i + 1]?.startsWith('fpr:') ? [lines[i + 1].split(':')[9]] : []));
}

describe('release signing (#523)', () => {
    test('release-key.sh pins the release key', () => {
        const sh = read('packaging/linux/release-key.sh');
        expect(sh).toMatch(new RegExp(`^RELEASE_KEY_FINGERPRINT=${RELEASE_KEY_FINGERPRINT}$`, 'm'));
        expect(sh).toMatch(new RegExp(`^RELEASE_KEY_FILE=${KEY_FILE.replace(/\./g, '\\.')}$`, 'm'));
    });

    test("the repository's public key is the pinned key, and only its public half", () => {
        const file = path.join(root, 'packaging/linux', KEY_FILE);
        expect(keyFingerprintOf(file)).toEqual([RELEASE_KEY_FINGERPRINT]);
        const asc = readFileSync(file, 'utf8');
        expect(asc).toContain('-----BEGIN PGP PUBLIC KEY BLOCK-----');
        expect(asc).not.toContain('PRIVATE KEY');
    });

    test('makeKey makes a key the tests can sign with', () => {
        const home = newGnupgHome();
        expect(makeKey(home)).toMatch(/^[0-9A-F]{40}$/);
    });
});
