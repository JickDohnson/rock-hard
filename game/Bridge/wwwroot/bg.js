// The player's own background (Settings → Customize): one picture or video, kept on this computer
// (IndexedDB), shown behind the highway for songs without a background of their own.

const DB = "rhythm-background", STORE = "files", KEY = "background";
let cached = null;   // { url, video } while the page is open

function open() {
  return new Promise((resolve, reject) => {
    const req = indexedDB.open(DB, 1);
    req.onupgradeneeded = () => req.result.createObjectStore(STORE);
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}
async function run(mode, fn) {
  const db = await open();
  try {
    return await new Promise((resolve, reject) => {
      const tx = db.transaction(STORE, mode);
      const req = fn(tx.objectStore(STORE));
      tx.oncomplete = () => resolve(req?.result);
      tx.onerror = () => reject(tx.error);
    });
  } finally { db.close(); }
}

// { url, video } for the saved background, or null.
export async function customBackground() {
  if (cached) return cached;
  try {
    const file = await run("readonly", (s) => s.get(KEY));
    if (!(file instanceof Blob)) return null;
    cached = { url: URL.createObjectURL(file), video: file.type.startsWith("video/") };
    return cached;
  } catch { return null; }
}
export async function setCustomBackground(file) {
  await run("readwrite", (s) => s.put(file, KEY));
  if (cached) URL.revokeObjectURL(cached.url);
  cached = null;
}
export async function clearCustomBackground() {
  await run("readwrite", (s) => s.delete(KEY));
  if (cached) URL.revokeObjectURL(cached.url);
  cached = null;
}
