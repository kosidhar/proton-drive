import { spawnSync } from 'node:child_process';

// The versions /api/status reports, so the app's About & help card can say when the daemon or the drive helper isn't
// the app's version: a mixed install, such as an AppImage next to an older package (#96).

/** Runs `<helper> --version`: its output when it exits 0 within the timeout, else null (no such file, an older helper
 *  that rejects the flag, a hang). */
export function runHelperVersion(helperPath: string, timeoutMs = 2000): string | null {
    const result = spawnSync(helperPath, ['--version'], { encoding: 'utf8', timeout: timeoutMs, stdio: ['ignore', 'pipe', 'ignore'] });
    return result.status === 0 && typeof result.stdout === 'string' ? result.stdout : null;
}

/** The helper's version, from its `protondrive-vfs X.Y.Z` line; null without a helper or a line. */
export function helperVersion(helperPath: string | null, run: (path: string) => string | null = runHelperVersion): string | null {
    if (!helperPath) return null;
    const output = run(helperPath);
    return output?.match(/^protondrive-vfs (\S+)$/m)?.[1] ?? null;
}
