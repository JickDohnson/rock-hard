// For glass.html, the page that covers GTA: hears where the phone's glass is, and nothing else.
const { ipcRenderer, contextBridge } = require("electron");
let place = () => {};
ipcRenderer.on("glass", (_e, m) => place(m));
contextBridge.executeInMainWorld({ args: [(fn) => { place = fn; }], func: (listen) => listen((m) => globalThis.onGlass?.(m)) });
