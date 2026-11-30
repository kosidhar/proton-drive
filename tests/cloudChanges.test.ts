import { describe, expect, test } from 'bun:test';

import { watchCloudChanges } from '../src/sync/cloudChanges';

// A client of the SDK's shape, with each call held until the test lets it go, and what the watch was told, in order
const watching = () => {
    const told: string[] = [];
    let running = 0;
    const watch = {
        began: () => {
            running += 1;
            told.push('began');
        },
        ended: () => {
            running -= 1;
            told.push('ended');
        },
    };
    const gate = () => {
        let open!: () => void;
        let fail!: (error: Error) => void;
        const shut = new Promise<void>((resolve, reject) => {
            open = resolve;
            fail = reject;
        });
        return { shut, open, fail };
    };
    return { told, watch, running: () => running, gate };
};

describe('watchCloudChanges: every call that may change Proton Drive, from its start until it is over (#561)', () => {
    test('a read is not watched', async () => {
        const w = watching();
        const client = watchCloudChanges(
            {
                getNode: async (uid: string) => ({ uid }),
                iterateFolderChildren: async function* () {
                    yield 1;
                },
                getFileRevisionDownloader: async () => ({}),
            },
            w.watch,
        );
        expect(await client.getNode('a')).toEqual({ uid: 'a' });
        for await (const _ of client.iterateFolderChildren()) {
            // nothing
        }
        await client.getFileRevisionDownloader();
        expect(w.told).toEqual([]);
    });

    test('a change is watched until its promise settles, resolved or rejected', async () => {
        const w = watching();
        const first = w.gate();
        const second = w.gate();
        const gates = [first, second];
        const client = watchCloudChanges(
            {
                createFolder: async (name: string) => {
                    await gates.shift()!.shut;
                    return { name };
                },
            },
            w.watch,
        );
        const made = client.createFolder('F');
        expect(w.running()).toBe(1);
        first.open();
        expect(await made).toEqual({ name: 'F' });
        expect(w.running()).toBe(0);
        const refused = client.createFolder('G');
        expect(w.running()).toBe(1);
        second.fail(new Error('refused'));
        await expect(refused).rejects.toThrow('refused');
        expect(w.told).toEqual(['began', 'ended', 'began', 'ended']);
    });

    test('a call that throws at once is over at once', () => {
        const w = watching();
        const client = watchCloudChanges(
            {
                renameNode: () => {
                    throw new Error('bad name');
                },
            },
            w.watch,
        );
        expect(() => client.renameNode()).toThrow('bad name');
        expect(w.told).toEqual(['began', 'ended']);
    });

    test('a change by steps (trashNodes, moveNodes) is running from its first step to its end, and never if never stepped', async () => {
        const w = watching();
        const gate = w.gate();
        const client = watchCloudChanges(
            {
                trashNodes: async function* (uids: string[]) {
                    for (const uid of uids) {
                        await gate.shut;
                        yield { uid, ok: true };
                    }
                },
            },
            w.watch,
        );
        client.trashNodes(['never']); // nothing goes out until it is stepped (the call itself is told, and over at once)
        expect(w.running()).toBe(0);
        const trashing = (async () => {
            const done: string[] = [];
            for await (const result of client.trashNodes(['a', 'b'])) done.push(result.uid);
            return done;
        })();
        await Bun.sleep(1);
        expect(w.running()).toBe(1);
        gate.open();
        expect(await trashing).toEqual(['a', 'b']);
        expect(w.running()).toBe(0);
        // Left after its first step: over then
        for await (const _ of client.trashNodes(['c', 'd'])) break;
        expect(w.running()).toBe(0);
        expect(w.told.filter((t) => t === 'began').length).toBe(w.told.filter((t) => t === 'ended').length);
    });

    test('an upload is watched from its start until its completion settles, when the file lands, however that ends', async () => {
        const w = watching();
        const landed = w.gate();
        const failed = w.gate();
        const completions = [landed, failed];
        const client = watchCloudChanges(
            {
                getFileUploader: async () => ({
                    uploadFromStream: async () => {
                        const done = completions.shift()!;
                        return { completion: async () => (await done.shut, { nodeUid: 'n' }), pause: () => {} };
                    },
                }),
            },
            w.watch,
        );
        const uploader = await client.getFileUploader();
        expect(w.running()).toBe(0); // asked for an uploader: nothing sent yet
        const controller = await uploader.uploadFromStream();
        expect(w.running()).toBe(1); // sent, not landed
        landed.open();
        expect(await controller.completion()).toEqual({ nodeUid: 'n' });
        await Bun.sleep(1);
        expect(w.running()).toBe(0);
        const second = await uploader.uploadFromStream();
        expect(w.running()).toBe(1);
        failed.fail(new Error('upload failed'));
        await expect(second.completion()).rejects.toThrow('upload failed');
        await Bun.sleep(1);
        expect(w.running()).toBe(0);
        expect(w.told).toEqual(['began', 'ended', 'began', 'ended', 'began', 'ended']);
    });

    test('an upload refused at its start is over then', async () => {
        const w = watching();
        const client = watchCloudChanges(
            {
                getFileRevisionUploader: async () => ({
                    uploadFromStream: async () => {
                        throw new Error('Node not found');
                    },
                }),
            },
            w.watch,
        );
        const uploader = await client.getFileRevisionUploader();
        await expect(uploader.uploadFromStream()).rejects.toThrow('Node not found');
        expect(w.running()).toBe(0);
    });

    test('a call the SDK may add later, not known to be a read, is taken for a change', async () => {
        const w = watching();
        const client = watchCloudChanges({ somethingNew: async () => 1 }, w.watch);
        await client.somethingNew();
        expect(w.told).toEqual(['began', 'ended']);
    });

    test('what is set on it is set on the client, as tests do to replace a call', async () => {
        const w = watching();
        const raw: { getNode: (uid: string) => Promise<string> } = { getNode: async () => 'old' };
        const client = watchCloudChanges(raw, w.watch);
        client.getNode = async () => 'new';
        expect(await raw.getNode('x')).toBe('new');
        expect(await client.getNode('x')).toBe('new');
    });
});
