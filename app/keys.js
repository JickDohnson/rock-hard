// Windows key codes (what the game's input uses) → what a web page sees.
const named = { 8: ["Backspace"], 9: ["Tab"], 13: ["Enter", "Enter", "\r"], 27: ["Escape"], 32: ["Space", " ", " "], 33: ["PageUp"], 34: ["PageDown"],
  35: ["End"], 36: ["Home"], 37: ["ArrowLeft"], 38: ["ArrowUp"], 39: ["ArrowRight"], 40: ["ArrowDown"], 45: ["Insert"], 46: ["Delete"],
  16: ["ShiftLeft", "Shift"], 17: ["ControlLeft", "Control"], 18: ["AltLeft", "Alt"], 0xa0: ["ShiftLeft", "Shift"], 0xa1: ["ShiftRight", "Shift"],
  0xa2: ["ControlLeft", "Control"], 0xa3: ["ControlRight", "Control"], 0xa4: ["AltLeft", "Alt"], 0xa5: ["AltRight", "Alt"] };
const marks = { 0xba: "Semicolon", 0xbb: "Equal", 0xbc: "Comma", 0xbd: "Minus", 0xbe: "Period", 0xbf: "Slash", 0xc0: "Backquote", 0xdb: "BracketLeft",
  0xdc: "Backslash", 0xdd: "BracketRight", 0xde: "Quote", 0x6a: "NumpadMultiply", 0x6b: "NumpadAdd", 0x6d: "NumpadSubtract", 0x6e: "NumpadDecimal", 0x6f: "NumpadDivide" };
exports.keyOf = (vk, mods, typed) => {
  const base = { windowsVirtualKeyCode: vk, modifiers: (mods & 1 ? 2 : 0) | (mods & 2 ? 8 : 0) | (mods & 4 ? 1 : 0) };   // Ctrl, Shift, Alt
  if (named[vk]) { const [code, key = code, text] = named[vk]; return { ...base, code, key, text }; }
  const code = vk >= 0x41 && vk <= 0x5a ? `Key${String.fromCharCode(vk)}` : vk >= 0x30 && vk <= 0x39 ? `Digit${vk - 0x30}`
    : vk >= 0x60 && vk <= 0x69 ? `Numpad${vk - 0x60}` : vk >= 0x70 && vk <= 0x7b ? `F${vk - 0x6f}` : marks[vk];
  if (!code) return null;
  if (code[0] === "F" && vk < 0x80 && vk >= 0x70) return { ...base, code, key: code };
  const plain = vk >= 0x41 && vk <= 0x5a ? String.fromCharCode(mods & 2 ? vk : vk + 32) : vk >= 0x30 && vk <= 0x39 ? String.fromCharCode(vk) : "";
  const text = mods & 1 ? "" : typed || plain;
  return { ...base, code, key: text || plain || code, text: text || undefined };
};
