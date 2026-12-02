import { afterAll, describe, expect, test } from 'bun:test';
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { chmodSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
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

// This version's release files, in the order SHA256SUMS lists them
function releaseFiles(version: string): string[] {
    const base = `kosidhar-protondrive-${version}-linux`;
    return [`${base}-amd64.deb`, `${base}-x86_64.rpm`, `${base}-x86_64.tar.gz`, `${base}-x86_64.AppImage`, 'PKGBUILD'];
}

interface Release {
    root: string;
    dist: string;
    gnupg: string;
    fpr: string;
    files: string[];
    rpmsignLog: string;
    env: Record<string, string | undefined>;
    run(script: string, args?: string[]): { status: number | null; stdout: string; stderr: string };
}

// A copy of the release scripts in a temporary tree, pinned to a throwaway key, with dummy release files (and an old
// version's .deb) and a stub rpmsign that logs its arguments and appends "signed" to the .rpm
function makeRelease(opts: { version?: string; signingSubkey?: boolean } = {}): Release {
    const version = opts.version ?? '9.9.9';
    const tree = tempDir('pd-release-');
    const linux = path.join(tree, 'packaging/linux');
    mkdirSync(linux, { recursive: true });
    for (const script of ['sign-release.sh', 'check-signatures.sh']) {
        const src = path.join(root, 'packaging/linux', script);
        if (existsSync(src)) {
            copyFileSync(src, path.join(linux, script));
            chmodSync(path.join(linux, script), 0o755);
        }
    }
    const gnupg = newGnupgHome();
    const fpr = makeKey(gnupg, { signingSubkey: opts.signingSubkey });
    writeFileSync(path.join(linux, 'release-key.sh'), `RELEASE_KEY_FINGERPRINT=${fpr}\nRELEASE_KEY_FILE=${KEY_FILE}\n`);
    writeFileSync(path.join(linux, KEY_FILE), gpg(gnupg, ['--armor', '--export', fpr]).stdout);
    writeFileSync(path.join(tree, 'package.json'), JSON.stringify({ version }));
    const dist = path.join(tree, 'dist/release');
    mkdirSync(dist, { recursive: true });
    const files = releaseFiles(version);
    for (const name of [...files, 'kosidhar-protondrive-0.1.0-linux-amd64.deb']) writeFileSync(path.join(dist, name), `${name}\n`);
    const bin = path.join(tree, 'bin');
    mkdirSync(bin);
    writeFileSync(path.join(bin, 'rpmsign'), '#!/bin/sh\nprintf \'%s\\n\' "$*" >> "$RPMSIGN_LOG"\nfor last; do :; done\nprintf \'signed\\n\' >> "$last"\n');
    chmodSync(path.join(bin, 'rpmsign'), 0o755);
    const rpmsignLog = path.join(tree, 'rpmsign.log');
    const env = { ...process.env, PATH: `${bin}:${process.env.PATH}`, GNUPGHOME: gnupg, RPMSIGN_LOG: rpmsignLog };
    const run = (script: string, args: string[] = []) => {
        const r = spawnSync(path.join(linux, script), args, { encoding: 'utf8', env, cwd: tree });
        return { status: r.status, stdout: r.stdout, stderr: r.stderr };
    };
    return { root: tree, dist, gnupg, fpr, files, rpmsignLog, env, run };
}

const sha256 = (file: string): string => createHash('sha256').update(readFileSync(file)).digest('hex');
const rpmsignCalls = (release: Release): string[] =>
    existsSync(release.rpmsignLog) ? readFileSync(release.rpmsignLog, 'utf8').trim().split('\n') : [];

// What a signed release looks like: SHA256SUMS lists this version's files with their current hashes, and
// SHA256SUMS.asc is a valid signature over it from the pinned key
function expectSigned(release: Release): void {
    const sums = readFileSync(path.join(release.dist, 'SHA256SUMS'), 'utf8').trim().split('\n');
    const parsed = sums.map((line) => line.match(/^([0-9a-f]{64}) {2}(.+)$/));
    expect(parsed.every(Boolean)).toBe(true);
    expect(parsed.map((m) => m![2])).toEqual(release.files);
    for (const m of parsed) expect(m![1]).toBe(sha256(path.join(release.dist, m![2])));
    const verified = gpg(release.gnupg, ['--status-fd', '1', '--verify', path.join(release.dist, 'SHA256SUMS.asc'), path.join(release.dist, 'SHA256SUMS')]);
    expect(verified.stdout).toMatch(new RegExp(`^\\[GNUPG:\\] VALIDSIG .* ${release.fpr}$`, 'm'));
    expect(readFileSync(path.join(release.dist, KEY_FILE), 'utf8')).toBe(readFileSync(path.join(release.root, 'packaging/linux', KEY_FILE), 'utf8'));
}

describe('sign-release.sh (#523)', () => {
    test('signs the .rpm, then writes SHA256SUMS for this version and signs it', () => {
        const release = makeRelease();
        const result = release.run('sign-release.sh');
        expect(result.stderr).toBe('');
        expect(result.status).toBe(0);
        const calls = rpmsignCalls(release);
        expect(calls).toHaveLength(1);
        for (const part of ['--addsign', `_gpg_name ${release.fpr}`, '_gpg_digest_algo sha256', path.join(release.dist, release.files[1])]) {
            expect(calls[0]).toContain(part);
        }
        // The stub's "signed" line is in the .rpm the checksum covers: the checksums came after the rpm signature
        expect(readFileSync(path.join(release.dist, release.files[1]), 'utf8')).toEndWith('signed\n');
        expectSigned(release);
    });

    test('running it again still leaves a valid signature over the current files', () => {
        const release = makeRelease();
        expect(release.run('sign-release.sh').status).toBe(0);
        expect(release.run('sign-release.sh').status).toBe(0);
        expect(rpmsignCalls(release)).toHaveLength(2);
        expectSigned(release);
    });

    test("stops before signing anything when the key isn't in the keyring", () => {
        const release = makeRelease();
        writeFileSync(path.join(release.root, 'packaging/linux/release-key.sh'), `RELEASE_KEY_FINGERPRINT=0123456789ABCDEF0123456789ABCDEF01234567\nRELEASE_KEY_FILE=${KEY_FILE}\n`);
        const result = release.run('sign-release.sh');
        expect(result.status).not.toBe(0);
        expect(result.stderr).toContain("isn't in your keyring");
        expect(rpmsignCalls(release)).toEqual([]);
        expect(existsSync(path.join(release.dist, 'SHA256SUMS'))).toBe(false);
        expect(existsSync(path.join(release.dist, 'SHA256SUMS.asc'))).toBe(false);
    });

    test("stops when the repository's key file isn't the pinned key", () => {
        const release = makeRelease();
        const other = makeKey(release.gnupg);
        writeFileSync(path.join(release.root, 'packaging/linux', KEY_FILE), gpg(release.gnupg, ['--armor', '--export', other]).stdout);
        const result = release.run('sign-release.sh');
        expect(result.status).not.toBe(0);
        expect(result.stderr).toContain("doesn't match");
        expect(rpmsignCalls(release)).toEqual([]);
    });

    test("a missing key file stops it with a message, not silently", () => {
        const release = makeRelease();
        rmSync(path.join(release.root, 'packaging/linux', KEY_FILE));
        const result = release.run('sign-release.sh');
        expect(result.status).not.toBe(0);
        expect(result.stderr).toContain("doesn't match");
        expect(rpmsignCalls(release)).toEqual([]);
    });

    test('a missing package stops it before signing', () => {
        const release = makeRelease();
        rmSync(path.join(release.dist, release.files[3]));
        const result = release.run('sign-release.sh');
        expect(result.status).not.toBe(0);
        expect(result.stderr).toContain('is missing: run packaging/linux/package.sh first');
        expect(rpmsignCalls(release)).toEqual([]);
    });
});

// A release signed by sign-release.sh, and a way to re-sign a changed SHA256SUMS with any key in its keyring
function signedRelease(opts: { signingSubkey?: boolean } = {}): Release {
    const release = makeRelease(opts);
    expect(release.run('sign-release.sh').status).toBe(0);
    return release;
}
function resign(release: Release, fpr = release.fpr): void {
    const signed = gpg(release.gnupg, ['--batch', '--yes', '--local-user', fpr, '--armor', '--detach-sign', '--output',
        path.join(release.dist, 'SHA256SUMS.asc'), path.join(release.dist, 'SHA256SUMS')]);
    expect(signed.status).toBe(0);
}
const checkSignatures = (release: Release) => release.run('check-signatures.sh', [release.dist, '9.9.9']);
const sumsFile = (release: Release): string => path.join(release.dist, 'SHA256SUMS');

describe('check-signatures.sh (#523)', () => {
    test('passes a release signed with the pinned key', () => {
        const result = checkSignatures(signedRelease());
        expect(result.stderr).toBe('');
        expect(result.stdout).toMatch(/^PASS signature: /m);
        expect(result.stdout).not.toMatch(/^FAIL/m);
        expect(result.status).toBe(0);
    });

    test('fails a package changed after signing', () => {
        const release = signedRelease();
        writeFileSync(path.join(release.dist, release.files[0]), 'rebuilt\n', { flag: 'a' });
        const result = checkSignatures(release);
        expect(result.status).toBe(1);
        expect(result.stdout).toMatch(/^FAIL signature: .*kosidhar-protondrive-9\.9\.9-linux-amd64\.deb/m);
    });

    test('fails a SHA256SUMS changed after signing', () => {
        const release = signedRelease();
        const deb = path.join(release.dist, release.files[0]);
        writeFileSync(deb, 'swapped\n');
        const sums = readFileSync(sumsFile(release), 'utf8').replace(/^[0-9a-f]{64}(?= {2}kosidhar-protondrive-9\.9\.9-linux-amd64\.deb$)/m, sha256(deb));
        writeFileSync(sumsFile(release), sums);
        const result = checkSignatures(release);
        expect(result.status).toBe(1);
        expect(result.stdout).toMatch(/^FAIL signature: SHA256SUMS\.asc/m);
    });

    test('fails a signature from another key', () => {
        const release = signedRelease();
        resign(release, makeKey(release.gnupg));
        const result = checkSignatures(release);
        expect(result.status).toBe(1);
        expect(result.stdout).toMatch(/^FAIL signature: SHA256SUMS\.asc/m);
    });

    test('fails a SHA256SUMS that lists other files', () => {
        const fewer = signedRelease();
        writeFileSync(sumsFile(fewer), readFileSync(sumsFile(fewer), 'utf8').replace(/^.* {2}PKGBUILD\n/m, ''));
        resign(fewer);
        const more = signedRelease();
        const old = 'kosidhar-protondrive-0.1.0-linux-amd64.deb';
        writeFileSync(sumsFile(more), `${sha256(path.join(more.dist, old))}  ${old}\n`, { flag: 'a' });
        resign(more);
        for (const release of [fewer, more]) {
            const result = checkSignatures(release);
            expect(result.status).toBe(1);
            expect(result.stdout).toMatch(/^FAIL signature: SHA256SUMS must list /m);
        }
    });

    test('fails, without aborting, when SHA256SUMS.asc is missing', () => {
        const release = signedRelease();
        rmSync(path.join(release.dist, 'SHA256SUMS.asc'));
        const result = checkSignatures(release);
        expect(result.status).toBe(1);
        expect(result.stdout).toMatch(/^FAIL signature: SHA256SUMS\.asc/m);
        expect(result.stderr).toBe('');
    });

    test("fails when the release's copy of the key differs from the repository's", () => {
        const release = signedRelease();
        const other = makeKey(release.gnupg);
        writeFileSync(path.join(release.dist, KEY_FILE), gpg(release.gnupg, ['--armor', '--export', other]).stdout);
        const result = checkSignatures(release);
        expect(result.status).toBe(1);
        expect(result.stdout).toMatch(/^FAIL signature: .*kosidhar-protondrive-release-key\.asc/m);
    });

    test("fails when the repository's key file isn't the pinned key", () => {
        const release = signedRelease();
        const other = makeKey(release.gnupg);
        const exported = gpg(release.gnupg, ['--armor', '--export', other]).stdout;
        writeFileSync(path.join(release.root, 'packaging/linux', KEY_FILE), exported);
        writeFileSync(path.join(release.dist, KEY_FILE), exported);
        const result = checkSignatures(release);
        expect(result.status).toBe(1);
        expect(result.stdout).toMatch(/^FAIL signature: .*isn't the pinned release key/m);
    });

    test("passes a signature from the pinned key's signing subkey", () => {
        const result = checkSignatures(signedRelease({ signingSubkey: true }));
        expect(result.stdout).toMatch(/^PASS signature: /m);
        expect(result.status).toBe(0);
    });
});

describe('the docs say how to verify a download (#523)', () => {
    const shown = '59BA 0BB7 EB1B D663 2452  ED71 610B DB61 48EE 6FA2';

    test('README and INSTALL.md show the pinned fingerprint', () => {
        const pinned = read('packaging/linux/release-key.sh').match(/^RELEASE_KEY_FINGERPRINT=(\w+)$/m)?.[1];
        expect(shown.replace(/ /g, '')).toBe(pinned!);
        expect(read('README.md')).toContain(shown);
        expect(read('docs/INSTALL.md')).toContain(shown);
    });

    test('INSTALL.md says how to verify and how rpm systems import the key', () => {
        const doc = read('docs/INSTALL.md');
        for (const part of ['gpg --verify SHA256SUMS.asc SHA256SUMS', 'sha256sum -c SHA256SUMS --ignore-missing', KEY_FILE, 'sudo rpm --import']) {
            expect(doc).toContain(part);
        }
    });
});
