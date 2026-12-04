import { NodeType, type Logger, type NodeEntity, type ProtonDriveClient } from '@protontech/drive-sdk';

import { remoteNameProblem, syncableName } from '../sdk/node';
import { loadSharedWithMe } from '../sdk/paths';
import { docRecordOf, placeholderContent, placeholderName } from '../sync/docNodes';
import { DriveOpError, type VfsEntry } from '../sync/driveOps';
import { downloadNames } from './sharedWithMe';

// The virtual drive's read-only Shared with me folder (#629): what others share with the owner, as the Shared with me
// page lists it, listed live from Proton and kept in memory for a minute. Nothing here touches the sync: no index, no
// record, nothing in the backing store. Opened files are downloaded into a cache of their own.

export const SHARED_ROOT_NAME = 'Shared with me';
const LISTING_TTL_MS = 60_000;

// The folder's name at the top of the drive: a real item of My files keeps its name, and the folder is numbered
export function sharedRootName(taken: ReadonlySet<string>): string {
    if (!taken.has(SHARED_ROOT_NAME)) return SHARED_ROOT_NAME;
    for (let n = 1; ; n++) {
        const name = `${SHARED_ROOT_NAME} (${n})`;
        if (!taken.has(name)) return name;
    }
}

export interface SharedEntry extends VfsEntry {
    shared: true;
}

export interface SharedDriveDeps {
    sdk: Pick<ProtonDriveClient, 'iterateSharedWithMeNodeUids' | 'iterateNodes' | 'iterateFolderChildren'>;
    now(): number;
    // Where opened files are downloaded: never inside the backing store or the sync folder
    cacheDir: string;
    // Downloads the file to toPath, a path nothing is at
    fetchFile(node: NodeEntity, toPath: string): Promise<void>;
    freeBytes(dir: string): Promise<number>;
    // The apps the user blocked from downloading files by opening them (Settings)
    blockedApps(): string[];
    // Through redactingLogger: no addresses
    logger: Logger;
}

export interface SharedDrive {
    // A folder's entries; rel is relative to the shared folder, '' its top. Rejects with a DriveOpError: ENOENT for a
    // path that isn't there, ENOTDIR for a file on the way, EIO when Proton can't be asked and nothing was listed before
    children(rel: string): Promise<SharedEntry[]>;
    // Downloads a file into the cache, unless the cache holds its current revision, and answers the cached file's path
    hydrate(rel: string, opener?: string): Promise<{ path: string }>;
    // Forgets every listing: the next ask goes to Proton
    invalidate(): void;
    // Empties the cache and forgets every listing (sign-out)
    clearCache(): Promise<void>;
    // Removes cached files not opened for 30 days, and temps a stopped download left
    sweep(): Promise<void>;
}

interface Item {
    entry: SharedEntry;
    node: NodeEntity;
}

interface Listing {
    at: number;
    items: Map<string, Item>;
}

const TOP = 'top';

const mtimeOf = (node: NodeEntity) => (node.activeRevision?.claimedModificationTime ?? node.modificationTime).getTime();

// A node as an entry under the name it has here, or null when it can't have one (an undecryptable or unsafe name)
function entryOf(node: NodeEntity, parentUid: string): SharedEntry | null {
    if (!node.name.ok) return null;
    const doc = docRecordOf(node, parentUid);
    if (doc) {
        const content = placeholderContent(doc);
        return {
            name: placeholderName(doc),
            type: 'file',
            size: Buffer.byteLength(content),
            mtimeMs: doc.mtimeMs,
            placeholder: { kind: doc.kind, content },
            shared: true,
        };
    }
    const name = syncableName(node);
    if (name === null) return null;
    if (node.type === NodeType.Folder) return { name, type: 'folder', size: 0, mtimeMs: mtimeOf(node), shared: true };
    if (node.type !== NodeType.File) return null;
    return { name, type: 'file', size: node.activeRevision?.claimedSize ?? 0, mtimeMs: mtimeOf(node), shared: true };
}

// The top: the page's items, by share date (an inherited item has none and comes last), then uid. Two of one name are
// numbered as Downloads names are, so the older keeps the plain name
function topItems(nodes: NodeEntity[]): Map<string, Item> {
    const sharedAt = (n: NodeEntity) => n.membership?.inviteTime.getTime() ?? Number.POSITIVE_INFINITY;
    const sorted = [...nodes].sort((a, b) => sharedAt(a) - sharedAt(b) || (a.uid < b.uid ? -1 : a.uid > b.uid ? 1 : 0));
    const items = new Map<string, Item>();
    for (const node of sorted) {
        const entry = entryOf(node, '');
        if (!entry) continue;
        for (const name of downloadNames(entry.name)) {
            if (items.has(name)) continue;
            if (remoteNameProblem(name) !== null) break;
            items.set(name, { entry: { ...entry, name }, node });
            break;
        }
    }
    return items;
}

// A folder's children. Names are unique in a Proton folder; a Doc's placeholder gives way to a real item of its name
function folderItems(nodes: NodeEntity[], parentUid: string): Map<string, Item> {
    const items = new Map<string, Item>();
    const placeholders: Item[] = [];
    for (const node of nodes) {
        const entry = entryOf(node, parentUid);
        if (!entry) continue;
        if (entry.placeholder) placeholders.push({ entry, node });
        else if (!items.has(entry.name)) items.set(entry.name, { entry, node });
    }
    for (const p of placeholders) if (!items.has(p.entry.name)) items.set(p.entry.name, p);
    return items;
}

const byName = (a: SharedEntry, b: SharedEntry) => (a.name < b.name ? -1 : a.name > b.name ? 1 : 0);

export function createSharedDrive(deps: SharedDriveDeps): SharedDrive {
    const { sdk } = deps;
    const listings = new Map<string, Listing>();
    const fetching = new Map<string, Promise<Map<string, Item>>>();
    // Bumped by invalidate: a fetch that began before it is kept only as a fallback, never as fresh
    let generation = 0;

    async function fetchItems(uid: string): Promise<Map<string, Item>> {
        if (uid === TOP) return topItems(await loadSharedWithMe(sdk));
        return folderItems(await Array.fromAsync(sdk.iterateFolderChildren(uid)), uid);
    }

    // A folder's items: from memory for a minute, else from Proton, one fetch at a time; when Proton fails, the last
    // good listing of this run
    async function itemsOf(uid: string): Promise<Map<string, Item>> {
        const kept = listings.get(uid);
        if (kept && deps.now() - kept.at < LISTING_TTL_MS) return kept.items;
        const running = fetching.get(uid);
        if (running) return running;
        const started = generation;
        const pending = fetchItems(uid)
            .then((items) => {
                listings.set(uid, { at: started === generation ? deps.now() : Number.NEGATIVE_INFINITY, items });
                return items;
            })
            .catch((e: unknown) => {
                deps.logger.warn(`Shared with me: a listing failed: ${e instanceof Error ? e.message : String(e)}`);
                const last = listings.get(uid);
                if (last) return last.items;
                throw new DriveOpError('EIO', "Proton Drive couldn't list what is shared with you", { cause: e });
            })
            .finally(() => {
                if (fetching.get(uid) === pending) fetching.delete(uid);
            });
        fetching.set(uid, pending);
        return pending;
    }

    function partsOf(rel: string): string[] {
        if (rel === '') return [];
        const parts = rel.split('/');
        if (parts.some((p) => p === '' || p === '.' || p === '..')) throw new DriveOpError('ENOENT', 'Not in Shared with me');
        return parts;
    }

    // The item at a path (null for the top), walking down from the top
    async function itemAt(parts: string[]): Promise<Item | null> {
        let uid = TOP;
        let item: Item | null = null;
        for (const part of parts) {
            if (item && item.entry.type !== 'folder') throw new DriveOpError('ENOTDIR', 'Not a folder');
            item = (await itemsOf(uid)).get(part) ?? null;
            if (!item) throw new DriveOpError('ENOENT', 'Not in Shared with me');
            uid = item.node.uid;
        }
        return item;
    }

    return {
        async children(rel) {
            const item = await itemAt(partsOf(rel));
            if (item && item.entry.type !== 'folder') throw new DriveOpError('ENOTDIR', 'Not a folder');
            const items = await itemsOf(item ? item.node.uid : TOP);
            return [...items.values()].map((i) => i.entry).sort(byName);
        },

        async hydrate() {
            throw new DriveOpError('EIO', 'Not yet');
        },

        invalidate() {
            generation++;
            fetching.clear();
            for (const listing of listings.values()) listing.at = Number.NEGATIVE_INFINITY;
        },

        async clearCache() {
            generation++;
            fetching.clear();
            listings.clear();
        },

        async sweep() {},
    };
}
