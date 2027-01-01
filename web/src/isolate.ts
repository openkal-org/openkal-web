// A page shares memory with its workers only where it is isolated, which its server says in two headers. Where the server
// does not, as one that serves files and nothing else, a service worker says it for every answer: the page is loaded
// again once that is there.

const kTries = 2;
const kTried = "openkal-web: loaded again to be isolated";

/**
 * Whether the page is isolated. Where a service worker can make it so, the page is loaded again and this does not return; that
 * is tried twice at most, for a page that is loaded past its service worker, as by hand with all caches left out, has none.
 * `worker' is the address of src/workers/isolating.ts, bundled, in the directory of the page or above it.
 */
export async function isolated(worker: string): Promise<boolean> {
  if (crossOriginIsolated) {
    sessionStorage.removeItem(kTried);
    return true;
  }
  const tried = Number(sessionStorage.getItem(kTried)), { serviceWorker } = navigator;
  if (!serviceWorker || tried >= kTries) return false;
  sessionStorage.setItem(kTried, String(tried + 1));
  try {
    await serviceWorker.register(worker);
    await serviceWorker.ready;
  } catch {
    return false;
  }
  location.reload();
  return new Promise(() => {});
}
