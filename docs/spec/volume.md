# The volume

The files of a machine are kept in one file of the page's private storage. This document states its form. The form
has a number, 1; an implementation refuses one of a later number.

## 1. What it promises

- After any interruption, the volume read is the volume as it was at one moment: the last that was written whole, or
  the one that was being written.
- Everything that was done before a flush, by any program, is in the volume once the flush has succeeded.
- A change is written within a second without being asked for.
- That a flush outlasts the loss of power is not promised: what the engine's flush does to the device is not known to
  a page.

## 2. Layout

The file consists of units of 4096 bytes. Numbers outside of batches are little-endian.

| units | what |
|---|---|
| 0, 1 | two superblocks |
| others | parts of files, segments of the log, or nothing |

Which units are in use is recorded nowhere: it follows from the log.

**A superblock** says where the log begins. It is written to unit *generation* mod 2, so that the one before stays.
The valid one of the higher generation counts.

| at | size | |
|---|---|---|
| 0 | 8 | `okwebvol` |
| 8 | 4 | the form, 1 |
| 12 | 4 | CRC-32C of these 48 bytes with this field zero |
| 16 | 8 | generation, from 1 |
| 24 | 8 | where the log's first segment begins, in bytes |
| 32 | 8 | its size |
| 40 | 8 | the sequence of its first batch |

Where unit 0 is zero and unit 1 holds no valid superblock, a volume was begun and never finished, and the file is
taken as empty. Any other file without a valid superblock is no volume, and is left as it is.

## 3. The log

The log is a chain of batches. A batch begins at a multiple of 512 bytes:

| at | size | |
|---|---|---|
| 0 | 4 | `okwb` |
| 4 | 4 | the size of the entries |
| 8 | 8 | the sequence: one more than that of the batch before |
| 16 | 4 | CRC-32C of these 24 bytes with this field zero, and of the entries |
| 20 | 4 | zero |
| 24 | | the entries |

The log ends at the first place that holds no batch of the expected sequence and sum, or where the file ends.

A batch holds what changed since the one before, and is taken whole or not at all. The first batch behind a
superblock holds the whole volume.

## 4. Entries

An entry is its kind and its fields. Numbers have seven bits a byte, the least first, the eighth set where more
follow. A text is its length and its bytes.

| kind | name | fields |
|---|---|---|
| 1 | node | identity; sort (1 file, 2 directory, 3 link, 4 other); flags (1 writable, 2 may be started); modified; changed; and of a file its size, of a link its target |
| 2 | part | file; index; unit; size |
| 3 | name | directory; node; text |
| 4 | unname | directory; text |
| 5 | gone | node |
| 6 | onward | where the next segment begins; its size |

- The root is node 1. Times are nanoseconds since 1970.
- A part is 65536 bytes of a file at index × 65536. Its bytes lie from the unit on, in as many units as they need.
  Size zero, with unit zero, is a part without bytes. What lies behind the bytes of a part reads as zero.
- A node entry for a file that has fewer parts than before ends those beyond.
- Several names of one node are hard links. A node without a name is not there.
- *Onward* is alone in its batch.

## 5. Writing

1. Parts that changed are written to units that nothing uses; never over the ones they replace.
2. Flush.
3. The batch that names them is written behind the last one. Where its segment has no room, a batch with *onward* goes
   there, and the batch into the new segment.
4. Flush.
5. The units that were replaced may be used again.

When the log since its beginning is longer than 4 MiB and than twice the whole volume's batch, the whole volume is
written as the first batch of a new segment. After its flush the superblock is written, and flushed; then the old
segments may be used again.

The first writing after a volume was opened does the same, and its sequence leaves out the next two. Of a writing that
was cut off, the batch may be there while the one with *onward* before it is not. That batch is not part of the log, and
would become one again if its sequence were given a second time.
