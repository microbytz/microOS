#!/usr/bin/env node

import fs from 'node:fs/promises';
import path from 'node:path';

const SECTOR_SIZE = 2048;
const SYSTEM_AREA_SECTORS = 16;
const BOOT_RECORD_LBA = 16;
const PVD_LBA = 17;
const TERMINATOR_LBA = 18;
const PATH_TABLE_L_LBA = 19;
const PATH_TABLE_M_LBA = 20;
const BOOT_CATALOG_LBA = 21;
const ROOT_DIR_LBA = 22;
const BOOT_IMAGE_LBA = 23;

const [, , inputArg, outputArg] = process.argv;

if (!inputArg || !outputArg) {
  console.error('Usage: node tools/make_iso.js <os-image.img> <gemini-os.iso>');
  process.exit(1);
}

const inputPath = path.resolve(inputArg);
const outputPath = path.resolve(outputArg);

const image = await fs.readFile(inputPath);
const imageSectors512 = Math.ceil(image.length / 512);
const bootImageIsoSectors = Math.ceil(image.length / SECTOR_SIZE);

if (imageSectors512 > 0xffff) {
  throw new Error(`Boot image is too large for El Torito sector count: ${imageSectors512} sectors`);
}

const totalSectors = BOOT_IMAGE_LBA + bootImageIsoSectors;
const iso = Buffer.alloc(totalSectors * SECTOR_SIZE, 0);
const now = new Date();

function writeBothEndian16(buffer, offset, value) {
  buffer.writeUInt16LE(value, offset);
  buffer.writeUInt16BE(value, offset + 2);
}

function writeBothEndian32(buffer, offset, value) {
  buffer.writeUInt32LE(value, offset);
  buffer.writeUInt32BE(value, offset + 4);
}

function encodeVolumeDate(date) {
  const buf = Buffer.alloc(17, 0x20);
  const year = String(date.getUTCFullYear()).padStart(4, '0');
  const month = String(date.getUTCMonth() + 1).padStart(2, '0');
  const day = String(date.getUTCDate()).padStart(2, '0');
  const hour = String(date.getUTCHours()).padStart(2, '0');
  const minute = String(date.getUTCMinutes()).padStart(2, '0');
  const second = String(date.getUTCSeconds()).padStart(2, '0');
  buf.write(`${year}${month}${day}${hour}${minute}${second}00`, 0, 'ascii');
  return buf;
}

function encodeDirDate(date) {
  const buf = Buffer.alloc(7);
  buf.writeUInt8(date.getUTCFullYear() - 1900, 0);
  buf.writeUInt8(date.getUTCMonth() + 1, 1);
  buf.writeUInt8(date.getUTCDate(), 2);
  buf.writeUInt8(date.getUTCHours(), 3);
  buf.writeUInt8(date.getUTCMinutes(), 4);
  buf.writeUInt8(date.getUTCSeconds(), 5);
  buf.writeInt8(0, 6);
  return buf;
}

function asFileId(value) {
  if (Buffer.isBuffer(value)) {
    return value;
  }
  return Buffer.from(value, 'ascii');
}

function makeDirRecord({ extent, size, flags, fileId, date }) {
  const id = asFileId(fileId);
  const needsPad = (id.length % 2) === 0 ? 1 : 0;
  const length = 33 + id.length + needsPad;
  const record = Buffer.alloc(length, 0);
  let offset = 0;
  record.writeUInt8(length, offset++);
  record.writeUInt8(0, offset++);
  writeBothEndian32(record, offset, extent);
  offset += 8;
  writeBothEndian32(record, offset, size);
  offset += 8;
  encodeDirDate(date).copy(record, offset);
  offset += 7;
  record.writeUInt8(flags, offset++);
  record.writeUInt8(0, offset++);
  record.writeUInt8(0, offset++);
  writeBothEndian16(record, offset, 1);
  offset += 4;
  record.writeUInt8(id.length, offset++);
  id.copy(record, offset);
  offset += id.length;
  if (needsPad) {
    record.writeUInt8(0, offset++);
  }
  return record;
}

function makePathTableEntry({ extent, parent, name }) {
  const id = Buffer.from(name, 'ascii');
  const needsPad = id.length % 2 === 0 ? 0 : 1;
  const entry = Buffer.alloc(8 + id.length + needsPad, 0);
  let offset = 0;
  entry.writeUInt8(id.length, offset++);
  entry.writeUInt8(0, offset++);
  entry.writeUInt32LE(extent, offset);
  offset += 4;
  entry.writeUInt16LE(parent, offset);
  offset += 2;
  id.copy(entry, offset);
  offset += id.length;
  if (needsPad) {
    entry.writeUInt8(0, offset++);
  }
  return entry;
}

function makeBootCatalog() {
  const catalog = Buffer.alloc(SECTOR_SIZE, 0);
  const validation = Buffer.alloc(32, 0);
  validation.writeUInt8(0x01, 0);
  validation.writeUInt8(0x00, 1);
  Buffer.from('GEMINI OS', 'ascii').copy(validation, 2);
  validation.writeUInt8(0x55, 30);
  validation.writeUInt8(0xaa, 31);

  let checksum = 0;
  for (let i = 0; i < 32; i += 2) {
    checksum = (checksum + validation.readUInt16LE(i)) & 0xffff;
  }
  checksum = (-checksum) & 0xffff;
  validation.writeUInt16LE(checksum, 28);
  validation.copy(catalog, 0);

  const initialEntry = Buffer.alloc(32, 0);
  initialEntry.writeUInt8(0x88, 0);
  initialEntry.writeUInt8(0x04, 1);
  initialEntry.writeUInt16LE(0x0000, 2);
  initialEntry.writeUInt8(0x00, 4);
  initialEntry.writeUInt8(0x00, 5);
  initialEntry.writeUInt16LE(imageSectors512, 6);
  initialEntry.writeUInt32LE(BOOT_IMAGE_LBA, 8);
  initialEntry.copy(catalog, 32);
  return catalog;
}

function makeBootRecord() {
  const descriptor = Buffer.alloc(SECTOR_SIZE, 0);
  descriptor.writeUInt8(0x00, 0);
  descriptor.write('CD001', 1, 'ascii');
  descriptor.writeUInt8(0x01, 6);
  Buffer.from('EL TORITO SPECIFICATION', 'ascii').copy(descriptor, 7);
  Buffer.from('GEMINI OS BOOT CATALOG', 'ascii').copy(descriptor, 39);
  descriptor.writeUInt32LE(BOOT_CATALOG_LBA, 71);
  return descriptor;
}

function makePrimaryVolumeDescriptor(rootDirRecord, pathTableSize) {
  const descriptor = Buffer.alloc(SECTOR_SIZE, 0);
  descriptor.writeUInt8(0x01, 0);
  descriptor.write('CD001', 1, 'ascii');
  descriptor.writeUInt8(0x01, 6);
  Buffer.from('GEMINI OS', 'ascii').copy(descriptor, 8);
  Buffer.from('GEMINI OS DOWNLOADABLE RELEASE', 'ascii').copy(descriptor, 40);
  writeBothEndian32(descriptor, 80, totalSectors);
  descriptor.fill(0, 88, 120);
  writeBothEndian16(descriptor, 120, 1);
  writeBothEndian16(descriptor, 124, 1);
  writeBothEndian16(descriptor, 128, SECTOR_SIZE);
  writeBothEndian32(descriptor, 132, pathTableSize);
  writeBothEndian32(descriptor, 140, PATH_TABLE_L_LBA);
  writeBothEndian32(descriptor, 144, 0);
  writeBothEndian32(descriptor, 148, PATH_TABLE_M_LBA);
  writeBothEndian32(descriptor, 152, 0);
  rootDirRecord.copy(descriptor, 156);
  Buffer.from('GEMINI OS RELEASE', 'ascii').copy(descriptor, 190);
  Buffer.from('OpenAI Codex', 'ascii').copy(descriptor, 318);
  Buffer.from('Gemini OS build pipeline', 'ascii').copy(descriptor, 446);
  encodeVolumeDate(now).copy(descriptor, 813);
  encodeVolumeDate(now).copy(descriptor, 830);
  descriptor.writeUInt8(1, 881);
  return descriptor;
}

function makeVolumeTerminator() {
  const descriptor = Buffer.alloc(SECTOR_SIZE, 0);
  descriptor.writeUInt8(0xff, 0);
  descriptor.write('CD001', 1, 'ascii');
  descriptor.writeUInt8(0x01, 6);
  return descriptor;
}

function makeRootDir(rootDirSize) {
  const rootRecord = makeDirRecord({
    extent: ROOT_DIR_LBA,
    size: rootDirSize,
    flags: 0x02,
    fileId: Buffer.from([0x00]),
    date: now,
  });

  const entries = [
    makeDirRecord({ extent: ROOT_DIR_LBA, size: rootDirSize, flags: 0x02, fileId: Buffer.from([0x00]), date: now }),
    makeDirRecord({ extent: ROOT_DIR_LBA, size: rootDirSize, flags: 0x02, fileId: Buffer.from([0x01]), date: now }),
    makeDirRecord({ extent: BOOT_CATALOG_LBA, size: SECTOR_SIZE, flags: 0x00, fileId: 'BOOT.CAT;1', date: now }),
    makeDirRecord({ extent: BOOT_IMAGE_LBA, size: image.length, flags: 0x00, fileId: 'OSIMAGE.IMG;1', date: now }),
  ];

  const rootDir = Buffer.alloc(rootDirSize, 0);
  let offset = 0;
  for (const entry of entries) {
    entry.copy(rootDir, offset);
    offset += entry.length;
  }
  return { rootRecord, rootDir };
}

const pathTableEntry = makePathTableEntry({ extent: ROOT_DIR_LBA, parent: 1, name: '\0' });
const pathTable = Buffer.alloc(SECTOR_SIZE, 0);
pathTableEntry.copy(pathTable, 0);

const { rootRecord, rootDir } = makeRootDir(SECTOR_SIZE);
const bootCatalog = makeBootCatalog();
const bootRecord = makeBootRecord();
const volumeDescriptor = makePrimaryVolumeDescriptor(rootRecord, pathTableEntry.length);
const terminator = makeVolumeTerminator();

bootRecord.copy(iso, BOOT_RECORD_LBA * SECTOR_SIZE);
volumeDescriptor.copy(iso, PVD_LBA * SECTOR_SIZE);
terminator.copy(iso, TERMINATOR_LBA * SECTOR_SIZE);
pathTable.copy(iso, PATH_TABLE_L_LBA * SECTOR_SIZE);
pathTable.copy(iso, PATH_TABLE_M_LBA * SECTOR_SIZE);
bootCatalog.copy(iso, BOOT_CATALOG_LBA * SECTOR_SIZE);
rootDir.copy(iso, ROOT_DIR_LBA * SECTOR_SIZE);
image.copy(iso, BOOT_IMAGE_LBA * SECTOR_SIZE);

await fs.writeFile(outputPath, iso);
console.log(`Wrote ${path.basename(outputPath)} (${iso.length} bytes)`);
