import type { DitherMode } from "../types";

export const SCREEN_W = 800;
export const SCREEN_H = 480;
export const FRAME_BYTES = (SCREEN_W * SCREEN_H) / 8; // 48000 bytes

export interface PackedBitmapResult {
  packed: Uint8Array;
  preview: ImageData;
  hash: string;
}

/**
 * Convert RGBA ImageData (800x480) into GxEPD2 native 1-bit bitmap (0=black, 1=white, MSB first)
 * plus a crisp monochrome ImageData for 1:1 preview and a fast FNV-1a content hash for diffing.
 */
export function quantizeTo1Bit(
  src: ImageData,
  mode: DitherMode = "threshold",
  contrast = 0,
  threshold = 148
): PackedBitmapResult {
  const { width, height, data } = src;
  const gray = new Float32Array(width * height);
  const factor = (259 * (contrast + 255)) / (255 * (259 - contrast));

  for (let i = 0; i < width * height; i++) {
    const r = data[i * 4];
    const g = data[i * 4 + 1];
    const b = data[i * 4 + 2];
    const luma = 0.299 * r + 0.587 * g + 0.114 * b;
    const adj = factor * (luma - 128) + 128;
    gray[i] = adj < 0 ? 0 : adj > 255 ? 255 : adj;
  }

  const packed = new Uint8Array((width * height) / 8);
  const preview = new ImageData(width, height);
  const out = preview.data;

  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      const idx = y * width + x;
      const oldVal = gray[idx];
      const isWhite = oldVal >= threshold;
      const newVal = isWhite ? 255 : 0;
      const err = oldVal - newVal;

      if (mode === "atkinson") {
        // Atkinson dithering: diffuses 6/8 of error — super crisp & airy on B&W e-ink
        const e = err / 8;
        if (x + 1 < width) gray[idx + 1] += e;
        if (x + 2 < width) gray[idx + 2] += e;
        if (y + 1 < height) {
          if (x - 1 >= 0) gray[idx + width - 1] += e;
          gray[idx + width] += e;
          if (x + 1 < width) gray[idx + width + 1] += e;
        }
        if (y + 2 < height) {
          gray[idx + width * 2] += e;
        }
      } else if (mode === "floyd-steinberg") {
        if (x + 1 < width) gray[idx + 1] += (err * 7) / 16;
        if (y + 1 < height) {
          if (x - 1 >= 0) gray[idx + width - 1] += (err * 3) / 16;
          gray[idx + width] += (err * 5) / 16;
          if (x + 1 < width) gray[idx + width + 1] += (err * 1) / 16;
        }
      }

      // Pack bit: GxEPD2 native -> 1 = white, 0 = black
      if (isWhite) {
        packed[idx >> 3] |= 0x80 >> (idx & 7);
      }

      // Paper-like warm off-white preview tint for realism
      const p = idx * 4;
      out[p] = isWhite ? 243 : 22;
      out[p + 1] = isWhite ? 242 : 23;
      out[p + 2] = isWhite ? 236 : 25;
      out[p + 3] = 255;
    }
  }

  return {
    packed,
    preview,
    hash: fnv1aHex(packed),
  };
}

/** Extract an 8-pixel-aligned rectangular region from a full 800x480 packed bitmap */
export function extractRegionPacked(
  fullPacked: Uint8Array,
  x: number,
  y: number,
  w: number,
  h: number
): Uint8Array {
  const rowBytes = w / 8;
  const srcStride = SCREEN_W / 8;
  const srcByteX = x / 8;
  const region = new Uint8Array(rowBytes * h);
  for (let row = 0; row < h; row++) {
    const srcOff = (y + row) * srcStride + srcByteX;
    region.set(fullPacked.subarray(srcOff, srcOff + rowBytes), row * rowBytes);
  }
  return region;
}

export function fnv1aHex(bytes: Uint8Array): string {
  let h = 0x811c9dc5;
  for (let i = 0; i < bytes.length; i++) {
    h ^= bytes[i];
    h = Math.imul(h, 0x01000193);
  }
  return (h >>> 0).toString(16).padStart(8, "0");
}
