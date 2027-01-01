// The file a volume is kept in: one of the page's own (the origin's private file system), or with Node one of
// the machine's.
import type { Kept } from "./kernel.ts";

/** What the engines throw while another page, or the one before a reload, still has the file. */
const kTaken = ["NoModificationAllowedError", "InvalidStateError"];
const kPatience = 3000;

/** Whether it was done: an engine throws where there is no room, or where the file cannot be reached. */
function done(what: () => void): boolean {
  try {
    what();
    return true;
  } catch {
    return false;
  }
}

async function handleOf(file: any, name: string): Promise<any> {
  for (const begin = Date.now(); ; await new Promise((resolve) => setTimeout(resolve, 50)))
    try {
      return await file.createSyncAccessHandle();
    } catch (error: any) {
      if (!kTaken.includes(error?.name)) throw error;
      if (Date.now() - begin > kPatience) throw new Error(`the volume ${name} is open in another page`);
    }
}

/** The origin's files. A private window of WebKit's has none, and says that something was out of memory. */
export const directoryOfPage = (): Promise<any> =>
  (globalThis as any).navigator.storage.getDirectory().catch((error: Error) => {
    throw new Error(`this window keeps no files, as a private one does not (${error.message})`);
  });

async function keptByPage(name: string): Promise<[Kept, number]> {
  const { storage } = (globalThis as any).navigator;
  const file = await (await directoryOfPage()).getFileHandle(name, { create: true });
  const handle = await handleOf(file, name);
  const { quota = 0, usage = 0 } = await storage.estimate();
  return [{
    size: () => handle.getSize(),
    resize: (size) => done(() => handle.truncate(size)),
    read: (at, to) => handle.read(to, { at }) === to.length,
    write: (at, from) => {
      let written = 0;
      return done(() => void (written = handle.write(from, { at }))) && written === from.length;
    },
    flush: () => done(() => handle.flush()),
    close: () => handle.close(),
  }, Math.max(0, quota - usage) + handle.getSize()];
}

function keptByMachine(path: string, system: any): [Kept, number] {
  const { constants } = system;
  const file = system.openSync(path, constants.O_RDWR | constants.O_CREAT, 0o600);
  const { bavail, bsize } = system.statfsSync(path);
  const size = () => system.fstatSync(file).size;
  return [{
    size,
    resize: (size) => done(() => system.ftruncateSync(file, size)),
    read: (at, to) => system.readSync(file, to, 0, to.length, at) === to.length,
    write: (at, from) => system.writeSync(file, from, 0, from.length, at) === from.length,
    flush: () => done(() => system.fdatasyncSync(file)),
    close: () => system.closeSync(file),
  }, bavail * bsize + size()];
}

const systemOfNode = () => (globalThis as any).process?.getBuiltinModule?.("node:fs");

/** Whether there is a place for a volume. */
export const keepsFiles = async () => Boolean(systemOfNode()) || directoryOfPage().then(() => true, () => false);

/** The file, made where there is none, and how many bytes it may have. */
export async function openKept(name: string): Promise<[Kept, number]> {
  const system = systemOfNode();
  return system ? keptByMachine(name, system) : keptByPage(name);
}
