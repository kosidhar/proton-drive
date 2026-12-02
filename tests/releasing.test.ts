import { describe, expect, test } from 'bun:test';
import { lstatSync, mkdtempSync, readFileSync, readlinkSync, rmSync, statSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';

// How to release, and how to install on the owner's laptop, written down for any agent (#510)
const root = path.join(import.meta.dir, '..');
const read = (file: string): string => readFileSync(path.join(root, file), 'utf8');

describe('the release process is written down for every agent (#510)', () => {
    test('AGENTS.md and GEMINI.md link to CLAUDE.md, so every agent reads the same rules', () => {
        for (const name of ['AGENTS.md', 'GEMINI.md']) {
            expect(lstatSync(path.join(root, name)).isSymbolicLink()).toBe(true);
            expect(readlinkSync(path.join(root, name))).toBe('CLAUDE.md');
        }
        expect(read('CLAUDE.md')).toContain('`AGENTS.md` and `GEMINI.md` link to this file');
    });

    test('RELEASING.md covers the steps and the never-dos', () => {
        const doc = read('RELEASING.md');
        for (const step of [
            'bun run set-version X.Y.Z',
            'packaging/linux/package.sh',
            'packaging/linux/verify-release.sh',
            'packaging/linux/sign-release.sh',
            'gh release create vX.Y.Z --latest --title "vX.Y.Z"',
            'Not made by or affiliated with Proton AG',
        ]) {
            expect(doc).toContain(step);
        }
        expect(doc).toContain('**Never** pass `--native` or `--allow-newer-glibc` for a release');
        expect(doc).toContain('external-drive-ubuntu_sync@0.1.0-alpha');
        expect(doc).toContain('No AI attribution');
        expect(doc).toContain('RUST_VERSION');
        // Full releases, so the newest is Latest in the sidebar (#596)
        expect(doc).not.toContain('--prerelease');
        // Signed releases (#523): build, sign, verify, publish, with the signature and the key on the release
        const at = (s: string) => doc.indexOf(s);
        expect(at('packaging/linux/package.sh')).toBeLessThan(at('packaging/linux/sign-release.sh'));
        expect(at('packaging/linux/sign-release.sh')).toBeLessThan(at('packaging/linux/verify-release.sh'));
        expect(at('packaging/linux/verify-release.sh')).toBeLessThan(at('gh release create'));
        const publish = doc.slice(at('gh release create'), doc.indexOf('```', at('gh release create')));
        expect(publish).toContain('SHA256SUMS.asc');
        expect(publish).toContain('kosidhar-protondrive-release-key.asc');
        expect(doc).toContain('**Never** pass `--unsigned` for a release');
        expect(doc).not.toContain('sha256sum kosidhar-protondrive-X.Y.Z-*');
        // Signing needs rpm and the owner's key, said before the steps start (#523)
        const before = doc.slice(0, at('## Steps'));
        expect(before).toContain('sudo apt install rpm');
        expect(before).toContain('gpg --list-secret-keys');
    });

    test("CLAUDE.md's short version of the release signs before checking, and never checks --unsigned (#523)", () => {
        const releasing = read('CLAUDE.md').split('## Releasing')[1]!.split('\n## ')[0]!;
        const at = (s: string) => releasing.indexOf(s);
        expect(at('packaging/linux/sign-release.sh')).toBeGreaterThan(at('packaging/linux/package.sh'));
        expect(at('packaging/linux/sign-release.sh')).toBeLessThan(at('packaging/linux/verify-release.sh'));
        expect(releasing).toContain('never with `--unsigned`');
    });

    test('CLAUDE.md points to RELEASING.md and says how to install on the owner\'s laptop, backup first', () => {
        const rules = read('CLAUDE.md');
        expect(rules).toContain('## Releasing');
        expect(rules).toContain('Follow `RELEASING.md`');
        expect(rules).toContain("## Install on the owner's laptop");
        const install = rules.split("## Install on the owner's laptop")[1]!;
        const backup = install.indexOf('Back up the sync database first');
        const stop = install.indexOf('Stop everything');
        const installStep = install.indexOf('./packaging/linux/install.sh --user');
        expect(backup).toBeGreaterThan(0);
        expect(stop).toBeGreaterThan(backup);
        expect(installStep).toBeGreaterThan(stop);
        expect(install).toContain('s.backup(d)');
        expect(install).toContain("with the owner's OK");
    });

    test('verify-release.sh installs the .deb with apt in Ubuntu 22.04 and Debian 12 and starts every program', () => {
        const file = path.join(root, 'packaging', 'linux', 'verify-release.sh');
        expect(statSync(file).mode & 0o111).not.toBe(0);
        expect(Bun.spawnSync(['bash', '-n', file]).exitCode).toBe(0);
        const sh = readFileSync(file, 'utf8');
        expect(sh).toContain('IMAGES="${IMAGES:-ubuntu:22.04 debian:12}"');
        // Under pipefail, `tar -t | grep -q` fails when grep quits early and tar dies of SIGPIPE
        expect(sh).not.toMatch(/tar -tzf[^\n]*\|\s*grep -\w*q/);
        expect(sh).toContain('apt-get install -y -qq /pkgs/$DEB');
        for (const program of ['protondrive --version', 'protondrive-gui --version', 'protondrive-vfs']) {
            expect(sh).toContain(program);
        }
        expect(sh).toContain('error while loading shared libraries');
        expect(sh).toContain('exit "$failed"');
    });

    test('verify-release.sh and package.sh hold the same glibc limit', () => {
        const limit = (file: string): string | undefined => read(file).match(/^GLIBC_LIMIT=(\S+)$/m)?.[1];
        expect(limit('packaging/linux/verify-release.sh')).toBe('2.35');
        expect(limit('packaging/linux/package.sh')).toBe(limit('packaging/linux/verify-release.sh'));
    });

    test('verify-release.sh checks 32-bit CPIO and RPM header modes for rpm-ostree and INSTALL.md documents Fedora Atomic (#552)', () => {
        const sh = read('packaging/linux/verify-release.sh');
        expect(sh).toContain('FILEMODES:octal');
        expect(sh).toContain('rpm2cpio');
        expect(sh).toContain('check-rpm-modes.py');
        expect(sh).toContain('rpm-ostree');

        const install = read('docs/INSTALL.md');
        const section = install.split(/^## Fedora Atomic/m)[1]?.split(/^## /m)[0] ?? '';
        expect(section).toContain('rpm-ostree install ./kosidhar-protondrive-<version>-linux-x86_64.rpm');
        expect(section).toMatch(/reboot/i);
        expect(section).toContain('#appimage-any-distribution-nothing-to-install');

        // Build minimal newc (070701) CPIO streams to verify check-rpm-modes.py accepts clean modes and rejects
        // 32-bit stray bits such as Go's fs.ModeDir (0x80000000) that rpm-ostree fails on (#552).
        const cpioEntry = (name: string, mode: number, data = ''): Buffer => {
            const nameBuf = Buffer.from(`${name}\0`, 'utf8');
            const dataBuf = Buffer.from(data, 'utf8');
            const hex = (n: number) => (n >>> 0).toString(16).padStart(8, '0');
            const header = Buffer.from(
                '070701' +
                    hex(0) + // ino
                    hex(mode) +
                    hex(0) + // uid
                    hex(0) + // gid
                    hex(1) + // nlink
                    hex(0) + // mtime
                    hex(dataBuf.length) +
                    hex(0) + // devmajor
                    hex(0) + // devminor
                    hex(0) + // rdevmajor
                    hex(0) + // rdevminor
                    hex(nameBuf.length) +
                    hex(0), // check
                'ascii',
            );
            const pad = (len: number) => Buffer.alloc((4 - (len % 4)) % 4);
            return Buffer.concat([header, nameBuf, pad(header.length + nameBuf.length), dataBuf, pad(dataBuf.length)]);
        };
        const runChecker = (payload: Buffer) =>
            Bun.spawnSync(['python3', path.join(root, 'packaging/linux/check-rpm-modes.py')], {
                stdin: payload,
                stdout: 'pipe',
                stderr: 'pipe',
            });

        const good = Buffer.concat([
            cpioEntry('./usr/share/protondrive', 0o040755),
            cpioEntry('./usr/bin/protondrive', 0o100755, 'bin'),
            cpioEntry('./usr/share/protondrive/readme', 0o100644, 'hi'),
            cpioEntry('./usr/share/protondrive/link', 0o120777, 'readme'),
            cpioEntry('TRAILER!!!', 0),
        ]);
        const goodRes = runChecker(good);
        expect(goodRes.exitCode).toBe(0);
        expect(goodRes.stdout.toString()).toContain('cpio-ok: 4');

        // 0x800041ed = Go fs.ModeDir (0x80000000) | 040755 — the exact v0.1.0 bug that rpm-ostree rejected
        const badUpperBit = Buffer.concat([
            cpioEntry('./usr/share/licenses/kosidhar-protondrive', 0x800041ed),
            cpioEntry('TRAILER!!!', 0),
        ]);
        const badRes = runChecker(badUpperBit);
        expect(badRes.exitCode).toBe(1);
        expect(badRes.stdout.toString()).toContain('0x800041ed');

        // Truncated stream (missing TRAILER!!!) and empty archive must also fail
        expect(runChecker(cpioEntry('./usr/bin/protondrive', 0o100755)).exitCode).toBe(1);
        expect(runChecker(cpioEntry('TRAILER!!!', 0)).exitCode).toBe(1);
    });
});

describe("the release check proves Dolphin's plugin ships and loads (#593)", () => {
    test("verify-release.sh checks that each package carries Dolphin's plugin where Qt looks, and that it loads (#593)", () => {
        const file = path.join(root, 'packaging', 'linux', 'verify-release.sh');
        expect(Bun.spawnSync(['bash', '-n', file]).exitCode).toBe(0);
        const sh = read('packaging/linux/verify-release.sh');
        for (const part of [
            'PLUGIN_DEB_IMAGE="${PLUGIN_DEB_IMAGE:-debian:13}"',
            'check-dolphin-plugin.py',
            '/usr/lib/x86_64-linux-gnu/qt6/plugins/kf6/overlayicon/protondrive_overlay.so',
            '/usr/lib64/qt6/plugins/kf6/overlayicon/protondrive_overlay.so',
            'lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so',
            'python3-pyqt6',
            'libkf6kiocore6',
            'libKF6KIOCore.so.6()(64bit)',
            'install.sh --system',
            'install.sh --system --uninstall',
            "Qt 6 isn't installed, so Dolphin's status icons were skipped",
            'plugin-ok',
        ]) {
            expect(sh).toContain(part);
        }
        expect(sh).toContain('IMAGES="${IMAGES:-ubuntu:22.04 debian:12}"');
    });

    test("a plugin that won't load reaches the load message, and a bad tarball is a FAIL, not an abort (#593)", () => {
        const sh = read('packaging/linux/verify-release.sh');
        // The checker exits 1 on plugin-bad; as the container's last command that would read as "installing failed"
        // Five for Plasma 6, two more for Plasma 5's .deb and --system (#617); the user steps share theirs
        expect(sh.match(/^\s*python3 \/check-dolphin-plugin\.py \|\| true$/gm)?.length).toBe(7);
        expect(sh).not.toMatch(/^\s*python3 \/check-dolphin-plugin\.py$/m);
        // A missing or corrupt tarball must print FAIL and set failed=1 rather than abort under set -e
        expect(sh).not.toMatch(/^tar_listing="\$\(tar -tzf/m);
        expect(sh).toMatch(/if tar_listing="\$\(tar -tzf "\$DIST\/\$TAR"\)" && grep -Fqx "\$PLUGIN_TAR_PATH" <<<"\$tar_listing" \\\n\s*&& grep -Fqx "\$LOGIN_SCRIPT_TAR_PATH" <<<"\$tar_listing"; then/);
    });

    test('check-dolphin-plugin.py compiles and speaks plugin-ok / plugin-bad', () => {
        const script = path.join(root, 'packaging', 'linux', 'check-dolphin-plugin.py');
        const cache = mkdtempSync(path.join(tmpdir(), 'pycache-'));
        try {
            const res = Bun.spawnSync(['python3', '-m', 'py_compile', script], {
                env: { ...process.env, PYTHONPYCACHEPREFIX: cache },
            });
            expect(res.exitCode).toBe(0);
        } finally {
            rmSync(cache, { recursive: true, force: true });
        }
        const src = read('packaging/linux/check-dolphin-plugin.py');
        for (const part of ['QPluginLoader', 'inherits("KOverlayIconPlugin")', 'plugin-ok: ', 'plugin-bad: ']) {
            expect(src).toContain(part);
        }
    });

    test('the checker finds the plugin the way Dolphin does (#593)', () => {
        const src = read('packaging/linux/check-dolphin-plugin.py');
        // QT_PLUGIN_PATH folders first, then Qt's own: not only Qt's built-in plugin folder
        expect(src).toContain('libraryPaths()');
        expect(src).not.toContain('QLibraryInfo.path(');
        expect(src).toContain("plugin-bad: not in any of Qt's plugin folders: ");
        expect(src).toContain('os._exit(code)');
    });

    test('verify-release.sh requires the AppImage and checks the login script in the tarball (#593)', () => {
        const sh = read('packaging/linux/verify-release.sh');
        expect(sh).toContain('APPIMAGE_FILE="kosidhar-protondrive-$VERSION-linux-x86_64.AppImage"');
        expect(sh).toContain('for pkg in "$DEB" "$RPM" "$TAR" "$APPIMAGE_FILE" "$PKGBUILD_FILE"; do');
        expect(sh).toContain('$TAR_DIR/share/protondrive/protondrive-qt-plugins.sh');
        expect(sh).toContain('are ready to publish');
        expect(sh).toMatch(/\$APPIMAGE_FILE and \$PKGBUILD_FILE \(with Dolphin's plugin\) are ready to publish/);
    });

    test("verify-release.sh runs the tarball's install.sh --user in Debian 13 as a user (#593)", () => {
        const sh = read('packaging/linux/verify-release.sh');
        for (const part of [
            'useradd -m',
            'su "$USER_NAME" -c "$USER_SCRIPT"',
            './install.sh --user',
            'Dolphin shows them after you log out and back in.',
            '.config/plasma-workspace/env/protondrive-qt-plugins.sh',
            '.local/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so',
            './install.sh --user --uninstall',
        ]) {
            expect(sh).toContain(part);
        }
        // The step's own checks, from its heading to the AppImage's: Qt loads the user's copy, and the
        // uninstall succeeds and removes both files
        const start = sh.indexOf('as a user (tarball --user)...');
        const step = sh.slice(start, sh.indexOf('as a user (AppImage)...'));
        expect(start).toBeGreaterThan(-1);
        for (const check of [
            'grep -qx "plugin-ok: $USER_PLUGIN_EXPECTED" <<<"$out"',
            'grep -qx "uninstall: exit 0" <<<"$out"',
            'grep -qx "removed: $USER_PLUGIN_EXPECTED" <<<"$out"',
            'grep -qx "removed: /home/$USER_NAME/$USER_SCRIPT_REL" <<<"$out"',
        ]) {
            expect(step).toContain(check);
        }
    });

    test("verify-release.sh runs the AppImage's AppRun in Debian 13 as a user (#593)", () => {
        const sh = read('packaging/linux/verify-release.sh');
        for (const part of [
            '--appimage-extract',
            'APPIMAGE=/pkgs/$APPIMAGE_FILE',
            'squashfs-root/AppRun --version',
            '(AppImage)',
        ]) {
            expect(sh).toContain(part);
        }
        // The version is the first line of stdout alone: a warning on stderr can't take its place (#615)
        expect(sh).toContain('squashfs-root/AppRun --version 2>"$HOME/version.err" | head -1 | sed "s/^/app: /"');
        expect(sh).not.toMatch(/AppRun --version 2>&1/);
        // Every checker run keeps its `|| true`, and none is bare
        expect(sh).not.toMatch(/^\s*python3 \/check-dolphin-plugin\.py$/m);
        expect(sh).not.toMatch(/python3 \/check-dolphin-plugin\.py(?! \|\| true)/);
    });

    describe('the release check covers Plasma 5 (#617)', () => {
        const sh = () => read('packaging/linux/verify-release.sh');
        const between = (text: string, from: string, to: string) => {
            const a = text.indexOf(from);
            expect(a).toBeGreaterThan(-1);
            const b = text.indexOf(to, a + from.length);
            return text.slice(a, b === -1 ? undefined : b);
        };

        test('names the Plasma 5 paths and image', () => {
            for (const part of [
                'PLUGIN_KF5_IMAGE="${PLUGIN_KF5_IMAGE:-debian:12}"',
                'PLUGIN5_TAR_PATH="$TAR_DIR/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so"',
                'PLUGIN5_DEB_PATH=/usr/lib/x86_64-linux-gnu/qt5/plugins/kf5/overlayicon/protondrive_overlay.so',
                'PLUGIN5_RPM_PATH=/usr/lib64/qt5/plugins/kf5/overlayicon/protondrive_overlay.so',
                'USER_PLUGIN5_REL=.local/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so',
                'KF5_PACKAGES="python3-pyqt5 libkf5kiowidgets5"',
                'KF6_PACKAGES="python3-pyqt6 libkf6kiocore6"',
            ]) {
                expect(sh()).toContain(part);
            }
        });

        test('step 1 holds the Plasma 5 plugin to the glibc limit too', () => {
            const call = sh().split('\n').find((l) => l.includes('glibc-min.sh" '))!;
            expect(call).toContain('"$unpacked$PLUGIN5_DEB_PATH"');
        });

        test('the tarball must carry the Plasma 5 plugin', () => {
            expect(sh()).toMatch(/if grep -Fqx "\$PLUGIN5_TAR_PATH" <<<"\$\{tar_listing-\}"; then/);
        });

        test('the .deb and the .rpm list both plugins, each in its Qt folder', () => {
            const text = sh();
            expect(text).toContain('[ "$files" = "$(printf \'%s\\n\' "$PLUGIN5_DEB_PATH" "$PLUGIN_DEB_PATH")" ]');
            expect(text).toContain('[ "$files" = "$(printf \'%s\\n\' "$PLUGIN5_RPM_PATH" "$PLUGIN_RPM_PATH")" ]');
        });

        test('Debian 12 loads the .deb\'s Plasma 5 plugin with Qt 5', () => {
            const step = between(sh(), 'installing $DEB with PyQt5 and KIOWidgets', '==>');
            for (const part of ['"$PLUGIN_KF5_IMAGE"', '-e QT_MAJOR=5', '$KF5_PACKAGES', 'grep -qx "plugin-ok: $PLUGIN5_DEB_PATH" <<<"$out"']) {
                expect(step).toContain(part);
            }
        });

        test("Debian 12 runs the tarball's install.sh --system for Plasma 5, without the Qt 6 hint", () => {
            const step = between(sh(), "running the tarball's install.sh --system (Plasma 5)", '==>');
            for (const part of [
                '"$PLUGIN_KF5_IMAGE"',
                '-e QT_MAJOR=5',
                './install.sh --system',
                './install.sh --system --uninstall',
                'grep -qx "plugin-ok: $PLUGIN5_DEB_PATH" <<<"$out"',
                '! grep -Fq "$SKIP_LINE" <<<"$out"',
                'grep -qx "plugin-removed" <<<"$out"',
            ]) {
                expect(step).toContain(part);
            }
        });

        test('Debian 12 runs the tarball --user and the AppImage as a user, and Qt 5 loads the user copy', () => {
            const text = sh();
            expect(text).toContain('USER_PLUGIN5_EXPECTED="/home/$USER_NAME/$USER_PLUGIN5_REL"');
            const tar = between(text, 'as a user (tarball --user, Plasma 5)...', '==>');
            for (const part of [
                'run_as_user "$PLUGIN_KF5_IMAGE" "$KF5_PACKAGES" 5 "$USER_PLUGIN5_REL" "$TAR_USER_SCRIPT"',
                'grep -qx "plugin-ok: $USER_PLUGIN5_EXPECTED" <<<"$out"',
                'grep -qx "uninstall: exit 0" <<<"$out"',
                'grep -qx "removed: $USER_PLUGIN5_EXPECTED" <<<"$out"',
                'grep -qx "removed: /home/$USER_NAME/$USER_SCRIPT_REL" <<<"$out"',
            ]) {
                expect(tar).toContain(part);
            }
            const app = between(text, 'as a user (AppImage, Plasma 5)...', 'if [ "$failed" = 0 ]');
            for (const part of [
                'run_as_user "$PLUGIN_KF5_IMAGE" "$KF5_PACKAGES" 5 "$USER_PLUGIN5_REL" "$APPIMAGE_USER_SCRIPT"',
                'grep -qx "app: protondrive-gui $VERSION" <<<"$out"',
                'grep -qx "plugin-ok: $USER_PLUGIN5_EXPECTED" <<<"$out"',
            ]) {
                expect(app).toContain(part);
            }
            // The Plasma 6 user steps keep their image and packages
            expect(text).toContain('run_as_user "$PLUGIN_DEB_IMAGE" "$KF6_PACKAGES" 6 "$USER_PLUGIN_REL" "$TAR_USER_SCRIPT"');
            expect(text).toContain('run_as_user "$PLUGIN_DEB_IMAGE" "$KF6_PACKAGES" 6 "$USER_PLUGIN_REL" "$APPIMAGE_USER_SCRIPT"');
        });

        test('the checker loads with PyQt5 from kf5 when QT_MAJOR is 5', () => {
            const src = read('packaging/linux/check-dolphin-plugin.py');
            for (const part of ['QT_MAJOR', 'PyQt5', '"kf5"', 'PyQt6', '"kf6"']) {
                expect(src).toContain(part);
            }
        });
    });
});

describe('the release check checks signatures (#523)', () => {
    const sh = read('packaging/linux/verify-release.sh');

    test('it sources release-key.sh and takes --unsigned next to the version', () => {
        expect(sh).toMatch(/^\. "\$HERE\/release-key\.sh"$/m);
        expect(sh).toMatch(/^# Usage: packaging\/linux\/verify-release\.sh \[--unsigned\] \[version\]/m);
        expect(sh).toMatch(/^\s*--unsigned\) UNSIGNED=1 ;;$/m);
    });

    test('it checks the signatures unless --unsigned', () => {
        expect(sh).toContain('"$HERE/check-signatures.sh" "$DIST" "$VERSION" || failed=1');
        expect(sh).toMatch(/echo "SKIP signature: /);
    });

    test("Fedora's rpm checks the .rpm's signature with the release key", () => {
        expect(sh).toContain('dst=/release-key.asc,readonly');
        expect(sh).toContain('rpm --import /release-key.asc');
        expect(sh).toContain('rpm -K "/pkgs/$RPM"');
        expect(sh).toContain('"rpm-K: /pkgs/$RPM: digests signatures OK"');
    });

    test('an unsigned run ends with a warning, a signed one with ready to publish', () => {
        expect(sh).toContain("checked, but unsigned: don't publish");
        expect(sh).toContain('are ready to publish');
    });
});
