// JavaScript sample
import { readFile } from 'node:fs/promises';

const pattern = /^[a-z/]+\/(\d+)$/gi;

export async function load(path, { retries = 3 } = {}) {
  const text = await readFile(path, 'utf8');
  const half = text.length / 2;
  return `Loaded ${path} with ${text.split('\n').map((l) => `<${l}>`).join()}
    and ${half} of ${retries}`;
}

class Cache extends Map {
  #hits = 0;
  get(key) { this.#hits++; return super.get(key) ?? null; }
}
