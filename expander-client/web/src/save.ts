// SPDX-License-Identifier: GPL-3.0-or-later
/** A text as a file in the browser's downloads. */
export function saveText(name: string, text: string): void {
  const a = document.createElement("a");
  a.href = URL.createObjectURL(new Blob([text], { type: "text/plain" }));
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 10_000);
}
