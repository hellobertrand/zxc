<!--rfc
---
title: "ZXC: A Seekable, Block-Oriented Compressed File Format"
abbrev: ZXC Format
docname: draft-lebonnois-zxc-format-00
category: info
ipr: trust200902
area: Applications
submissionType: independent
keyword:
  - compression
  - lossless
  - lz77
  - random access

stand_alone: yes
pi:
  toc: yes
  tocompact: yes
  tocdepth: 3
  symrefs: yes
  sortrefs: yes
  comments: no
  inline: no
  iprnotified: no
  strict: yes

author:
  -
    ins: B. Lebonnois
    name: Bertrand Lebonnois
    email: zxc.codec@gmail.com

normative:
  RFC6838:
  RAPIDHASH:
    title: "rapidhash V3"
    target: https://github.com/Nicoshev/rapidhash/tree/rapidhash_v3
    author:
      -
        ins: N. De Carli
        name: Nicolas De Carli
    date: false

informative:
  RFC5116:
  RFC8878:
  LZ4:
    title: "LZ4 - Extremely fast compression"
    target: https://lz4.github.io/lz4/
    author:
      -
        ins: Y. Collet
        name: Yann Collet
    date: false
  PIVCO:
    title: "PivCo-Huffman"
    target: https://marcinzukowski.github.io/pivco-huffman/paper-1.0/ph.html
    author:
      -
        ins: M. Żukowski
        name: Marcin Żukowski
        asciiInitials: M.
        asciiSurname: Zukowski
        asciiFullname: Marcin Zukowski
    date: 2026
  ZXC-WP:
    title: "ZXC: High-Performance Asymmetric Lossless Compression"
    target: https://github.com/hellobertrand/zxc/blob/v1.0.0/docs/WHITEPAPER.md
    author:
      -
        ins: B. Lebonnois
        name: Bertrand Lebonnois
    date: 2026-11
  ZXC-IMPL:
    title: "ZXC reference implementation, version 1.0.0"
    target: https://github.com/hellobertrand/zxc/releases/tag/v1.0.0
    author:
      -
        ins: B. Lebonnois
        name: Bertrand Lebonnois
    date: 2026-11

-->
<!--rfc --- abstract -->

# ZXC: A Seekable, Block-Oriented Compressed File Format <!--gh-->

ZXC is a lossless data compression format designed for high
decompression throughput and random access. A ZXC file is a sequence
of independently decodable blocks, optionally indexed by a seek table,
so any block can be decompressed without reading the blocks before it.

This document describes the format, registers the "application/zxc"
media type, and specifies wire-format version 9, the format frozen
by version 1.0.0 of the reference implementation.

<!--rfc --- middle -->

# Introduction

ZXC is a general-purpose lossless compression format designed around
three goals:

1. Decompression throughput in the multi-gigabyte-per-second range
   on commodity CPUs, in the same family as LZ4 [\[LZ4\]](https://lz4.github.io/lz4/) rather than
   the higher-ratio family of Zstandard [\[RFC8878\]](https://www.rfc-editor.org/rfc/rfc8878).
2. Random access via an optional seek table appended to the archive,
   allowing constant-time navigation to any block.
3. Kernel-space friendliness: no dynamic allocation in the hot path,
   no dependency on the C standard I/O library, and a small
   self-contained core suitable for embedding in operating system
   kernels or freestanding environments.

The format is block-oriented. A frame is a sequence of independently
decodable blocks of a fixed maximum decompressed size, terminated by
a distinguished end-of-stream block and followed by a small footer
carrying the original source size, the frame's compressed size and,
when checksums are enabled, a digest of the whole frame. A file is one
or more frames back to back, so archives concatenated as they are
decode as one.

Three payload encodings are defined: RAW (uncompressed), SPL
(general LZ at higher ratio, with separated streams and optional
Huffman coding of literals), and PAK (general LZ at higher
throughput, with packed 32-bit sequence words).

This document specifies the on-disk binary format only. It does not
mandate any particular encoder strategy. Any byte sequence that
satisfies the syntactic and integrity constraints of this document
is a conforming ZXC stream.

# Conventions and Terminology

## Requirements Language

<!--rfc {::boilerplate bcp14-tagged} -->
The key words "MUST", "MUST NOT", "REQUIRED", "SHALL", "SHALL NOT", "SHOULD", "SHOULD NOT", "RECOMMENDED", "NOT RECOMMENDED", "MAY", and "OPTIONAL" in this document are to be interpreted as described in BCP 14 [\[RFC2119\]](https://www.rfc-editor.org/rfc/rfc2119) [\[RFC8174\]](https://www.rfc-editor.org/rfc/rfc8174) when, and only when, they appear in all capitals, as shown here. <!--gh-->

## Byte Order and Units

All multi-byte integers in this format are encoded in little-endian
byte order. Offsets are expressed in bytes and are zero-based from
the start of each enclosing structure unless otherwise stated.

## Definitions

- **Block**: A self-contained unit produced by the encoder, consisting of an 8-byte
  block header, a payload of Compressed Payload Size bytes, and an
  OPTIONAL 4-byte trailing checksum.

- **Frame**: A File Header, its data blocks, the EOF block, the SEK block when
  flagged, and the File Footer: the unit [Overall Structure of a ZXC File](#overall-structure-of-a-zxc-file) lays out.
  A file holds one or more frames ([Concatenated Frames](#concatenated-frames)).

- **Block size**: The maximum decompressed size of a single block, derived from the
  chunk-size code in the file header. A block size is a power of two
  in the range \[4 KiB, 2 MiB\].

- **Sequence**: In LZ-coded blocks, the triple (literal length, match length,
  match offset) emitted by the LZ77-style parser.

- **Conforming decoder**: An implementation that, given a syntactically valid ZXC stream
  produced by a conforming encoder for the same Format Version,
  reproduces the original input bytes exactly and detects every
  error condition listed in [Error Handling](#error-handling); the two checksum
  comparisons apply to a decoder that verifies checksums
  ([Minimum Conforming Decoder](#minimum-conforming-decoder)).

# Overall Structure of a ZXC File

A ZXC frame is the concatenation, in this order, of:

~~~
+-----------------------------+
|   File Header (16 bytes)    |
+-----------------------------+
|   Data Block #0             |
|   Data Block #1             |
|   ...                       |
|   Data Block #N-1           |
+-----------------------------+
|   EOF Block (8 bytes)       |
+-----------------------------+
|   SEK Block (if flagged)    |
+-----------------------------+
| File Footer (3 to 17 bytes, |
|   plus 8 with a digest)     |
+-----------------------------+
~~~

The File Footer always ends the frame. Its last byte gives the lengths
of its two sizes ([File Footer](#file-footer)), so a decoder MAY parse it back from
the end of the frame without reading the File Header.

The SEK block is present if and only if the File Header sets
HAS_SEEK_TABLE ([File Header](#file-header)). A conforming encoder MUST emit exactly
one EOF block per stream, then the SEK block when HAS_SEEK_TABLE = 1,
then the footer.

## Concatenated Frames

A file holds one or more frames back to back, each starting with the
Magic 0x9CB02EF5. Frames are independent: each has its own File Header,
block size, flags, block indices (the checksum seed of
[Per-Block Checksum](#per-block-checksum) restarts at 0) and File Footer. Their outputs are
concatenated in order, so two archives concatenated as they are decode to
their two sources concatenated.

After each File Footer, a decoder reads the next 4 bytes:

- at the end of the input, decoding is complete;
- the Magic starts the next frame;
- anything else, including 1 to 3 trailing bytes, MUST be rejected as
  corrupt data.

An empty input is truncated, and a bad Magic at offset 0 is a bad magic.
A single-frame file is the frame layout alone. Support for concatenated
frames is REQUIRED ([Minimum Conforming Decoder](#minimum-conforming-decoder)).

Each File Footer stores its frame's Compressed Frame Size, so a reader
MAY also walk the frames back from the end of the input without decoding
them ([SEK Block (Type 254)](#sek-block-type-254)).

# File Header

The File Header is 16 bytes long and is laid out as follows:

~~~
 Offset  Size  Field
 0x00    4     Magic
 0x04    1     Format Version
 0x05    1     Chunk Size Code
 0x06    1     Flags
 0x07    7     Reserved / Dictionary ID
 0x0E    2     Header Checksum
~~~

## Field Definitions

- **Magic (u32)**: MUST be 0x9CB02EF5. Stored little-endian, the on-disk byte
  sequence is F5 2E B0 9C.

- **Format Version (u8)**: The wire-format version. This document specifies version 9. A
  decoder implementing version N accepts 9 to N
  ([Compatibility Rules](#compatibility-rules)) and MUST reject any other value as an
  unsupported version ([Error Handling](#error-handling)).

- **Chunk Size Code (u8)**: Values from 12 to 21 inclusive are interpreted as exponents, where
  block size = 2^code. This yields valid block sizes from 4 KiB
  (code 12) to 2 MiB (code 21). The default block size in the
  reference implementation is 512 KiB (code 19). All other values
  MUST be rejected.

- **Flags (u8)**: Bit 7 (0x80) is HAS_CHECKSUM. When set, each data block carries a
  trailing 4-byte checksum of its decompressed bytes
  ([Per-Block Checksum](#per-block-checksum)) and the File Footer carries an Archive Digest
  ([Archive Digest](#archive-digest)). Bit 6 (0x40) is HAS_DICTIONARY; when set, the
  archive was compressed against a pre-trained dictionary
  ([Pre-Trained Dictionary Support](#pre-trained-dictionary-support)) and the Reserved field carries that dictionary's
  identifier. Bit 5 (0x20) is HAS_SEEK_TABLE; when set, a SEK block
  ([SEK Block (Type 254)](#sek-block-type-254)) sits between the EOF block and the File Footer, and
  when clear the footer follows the EOF block directly. Bits 0..3 encode
  the checksum algorithm identifier; value 0 denotes a 32-bit folding of
  the RapidHash function [\[RAPIDHASH\]](https://github.com/Nicoshev/rapidhash/tree/rapidhash_v3); other values are RESERVED and a
  decoder MUST reject them.
  Bit 4 is RESERVED; encoders MUST set it to zero and decoders MUST
  reject a header in which it is set.

- **Reserved / Dictionary ID**: 7 bytes. When HAS_DICTIONARY is clear, all seven bytes are
  RESERVED and encoders MUST set them to zero. When HAS_DICTIONARY is
  set, the four bytes at offsets 0x07..0x0A carry the Dictionary ID as
  a u32 in little-endian order ([File Header Encoding](#file-header-encoding)) and
  the three bytes at offsets 0x0B..0x0D MUST be zero. A decoder MUST
  reject a header in which a byte required to be zero is not.

- **Header Checksum (u16)**: The 16-bit header checksum of [Header Checksums](#header-checksums), computed over
  the 16-byte header with the two bytes at 0x0E..0x0F treated as
  zero.

# Block Container

Every block in a ZXC file begins with an 8-byte block header:

~~~
 Offset  Size  Field
 0x00    1     Block Type
 0x01    1     Block Flags
 0x02    1     Reserved
 0x03    4     Compressed Payload Size
 0x07    1     Header Checksum
~~~

## Block Types

The following Block Type values are assigned by this document:

| Value | Mnemonic | Reference          |
|------:|----------|--------------------|
|   0   | RAW      | [RAW Block (Type 0)](#raw-block-type-0)      |
|   1   | SPL      | [SPL Block (Type 1)](#spl-block-type-1)      |
|   2   | PAK      | [PAK Block (Type 2)](#pak-block-type-2)      |
|  254  | SEK      | [SEK Block (Type 254)](#sek-block-type-254)      |
|  255  | EOF      | [EOF Block (Type 255)](#eof-block-type-255)      |

All other values are unassigned. A decoder MUST reject any block
whose type is not defined for the version it implements, rather
than skipping it ([Compatibility Rules](#compatibility-rules)).

## Block Header Semantics

- **Block Flags (u8)**: RESERVED: no flag is defined. Encoders MUST write 0. Decoders MUST
  reject a non-zero value, whatever the block type
  ([Compatibility Rules](#compatibility-rules)).

- **Reserved (u8)**: MUST be set to 0 by encoders. Decoders MUST reject a non-zero
  value, whatever the block type, as for Block Flags.

- **Compressed Payload Size**: The size in bytes of the block payload. This size does NOT
  include the 8-byte block header nor the OPTIONAL trailing 4-byte
  checksum.

  For a data block (RAW, SPL, PAK) this size MUST NOT exceed the block
  size selected by the File Header's Chunk Size Code ([File Header](#file-header)).
  A block that would grow under compression falls back to RAW, whose
  payload equals its content, so the block size is reached exactly and
  never passed. Decoders MUST reject a larger value.

  This bound does not apply to the SEK block ([SEK Block (Type 254)](#sek-block-type-254)), which is
  not a data block: its payload is a table of block groups, an 8-byte
  anchor and one 4-byte size per data block, and therefore routinely
  exceeds the block size. Its Compressed Payload Size holds the table
  size folded to 32 bits ([SEK Layout](#sek-layout)).

- **Header Checksum (u8)**: The 8-bit header checksum of [Header Checksums](#header-checksums), computed over
  the 8-byte block header with byte 0x07 treated as zero.

## Decoded Block Sizes

An encoder MUST cut the source into blocks of exactly the block size,
the last one alone being allowed to be shorter, and MUST NOT emit a data
block that decodes to zero bytes: an empty source has no data block.
The seek table depends on this rule ([SEK Layout](#sek-layout)), which is how the
number of blocks follows from Source Size.

A decoder MUST reject a block that decodes to more than the block size.
It is not required to reject a short or empty block ahead of the last
one when it reads the frame sequentially, and the SEK block check does
not catch every such frame: N derived from Source Size can still equal
the block count. A decoder that reads a block through the seek table
rejects it instead ([Backward Reading](#backward-reading), step 8).

## Physical Block Layout

~~~
[ 8-byte Block Header ]
[ Payload (Compressed Payload Size bytes) ]
[ 4-byte Trailing Checksum (only if HAS_CHECKSUM=1, data blocks) ]
~~~

Only data blocks (RAW, SPL, PAK) carry the trailing checksum. The EOF
block (type 255) and the SEK block (type 254) MUST NOT carry one, even
when HAS_CHECKSUM=1 is set in the file header.

# RAW Block (Type 0)

A RAW block carries uncompressed data. The payload of a RAW block
is Compressed Payload Size bytes of literal input data, with no internal
sub-header.

~~~
decoded size = Compressed Payload Size
~~~

Encoders MAY emit a RAW block whenever a compressed encoding would
not yield a worthwhile size reduction. A conforming decoder MUST
support RAW blocks.

# SPL Block (Type 1)

The SPL block ("SPLit streams") is the primary
compressed encoding.
It uses an LZ77-style sequence stream with literal, token, offset,
and extras streams stored contiguously, and OPTIONAL Huffman coding
of the literal stream.

## SPL Payload Layout

~~~
+-------------------------------+
| SPL Header (12 bytes)         |
| Section descriptors (0/4/8 B) |
| Literals stream               |
| Tokens stream                 |
| Offsets stream                |
| Extras stream (+ slack pad)   |
+-------------------------------+
~~~

## SPL Header

~~~
 Offset  Size  Field
 0x00    4     Sequence Count
 0x04    4     Literal Count
 0x08    1     Literal Encoding
 0x09    1     Token Encoding
 0x0A    1     Match-Length Encoding
 0x0B    1     Offset Encoding
~~~

- **Sequence Count**: The number of LZ77 sequences encoded in the block.

- **Literal Count**: The total number of literal bytes the Literals section decodes to.

- **Literal Encoding**: 0 = RAW, 1 = RLE ([RLE Literal Section](#rle-literal-section)), 2 = Huffman
  ([Huffman Literal Section](#huffman-literal-section)), 3 = shared-table Huffman
  ([Shared-Table Huffman Literal Section](#shared-table-huffman-literal-section)).

- **Token Encoding**: 0 = RAW tokens, 2 = Huffman tokens.

- **Match-Length Encoding**: RESERVED; match lengths share the token byte.

- **Offset Encoding**: 0 = 16-bit offsets, 1 = 8-bit offsets.

Literal Encoding, Token Encoding, and Offset Encoding are closed value
sets: a SPL decoder MUST reject any value outside those listed above
rather than fall back to a default, so that unused values stay available
to a later format version.

Match-Length Encoding is RESERVED: encoders MUST write 0, and decoders
MUST ignore it ([Compatibility Rules](#compatibility-rules)).

## SPL Section Descriptors

Only the two section sizes that the header cannot imply are stored.
Each present descriptor is a little-endian u32, and they appear in
this order:

- **Literals Section Size**: Present when Literal Encoding != 0. The compressed size, in bytes, of
  the Literals section.

- **Tokens Section Size**: Present when Token Encoding = 2. The compressed size, in bytes, of the
  Tokens section.

A SPL block therefore carries 0, 4, or 8 bytes of descriptors.
Every other section size is derived from the header, and so cannot
be forged inconsistently with it:

- The Literals section decodes to Literal Count bytes. When Literal
  Encoding = 0 it also occupies Literal Count bytes on the wire, which
  is why no descriptor is written for it.
- The Tokens section occupies Sequence Count bytes when Token
  Encoding = 0.
- The Offsets section occupies Sequence Count bytes when Offset
  Encoding = 1, and twice that otherwise.
- The Extras section occupies whatever payload remains after the three
  sections above.

## Literal Section Slack

At least 32 bytes of payload MUST follow the Literals section:

~~~
 Compressed Payload Size - header - descriptors
   - Literals Section Size >= 32
~~~

Decoders copy literals with an over-reading wild copy, so these
trailing bytes keep a block's last copy inside its own payload. A
decoder MUST reject a block that does not satisfy the inequality
above.

The Tokens, Offsets, and Extras sections normally cover the
requirement on their own. When they do not, the encoder appends
zero padding, which falls inside the Extras residue and so needs no
wire field of its own; its contents are unconstrained and MUST NOT
be validated.

The same rule applies to PAK ([PAK Block (Type 2)](#pak-block-type-2)), where the Sequences
and Extras sections play the role of Tokens, Offsets, and Extras.

## Stream Content

- **Literals**: If Literal Encoding = 0, raw literal bytes. If Literal Encoding = 1,
  RLE-tokenised literals ([RLE Literal Section](#rle-literal-section)). If Literal
  Encoding = 2, Huffman-coded
  literals ([Huffman Literal Section](#huffman-literal-section)). If Literal Encoding = 3,
  Huffman-coded using the dictionary's shared literal table
  ([Shared-Table Huffman Literal Section](#shared-table-huffman-literal-section)); valid only in
  dictionary-compressed archives.

- **Tokens**: One byte per sequence, formed as (LL << 4) | ML. The high nibble is LL
  (literal length) and the low nibble is ML (match length minus the
  minimum match of 5). When Token Encoding = 0, the
  Sequence Count token bytes are stored verbatim and the Tokens
  section's compressed size equals Sequence Count. When Token
  Encoding = 2, the token bytes are Huffman-coded over
  the token alphabet using the [Huffman Literal Section](#huffman-literal-section) layout,
  including the inline 128-byte code-length header; the section's
  compressed size is the encoded payload size, and the decoder expands
  it back to Sequence Count bytes.

- **Offsets**: Sequence Count entries, each 1 byte if Offset Encoding = 1 or 2 bytes
  (little-endian) if Offset Encoding = 0. Stored values are biased: the
  decoder MUST add +1 to the stored value to obtain the actual match
  offset. This makes a stored offset of zero impossible by
  construction; the minimum decoded offset is 1.

- **Extras**: A sequence of prefix-varints ([Prefix Varint Encoding](#prefix-varint-encoding)) carrying the overflow
  values of [SPL Overflow Rules](#spl-overflow-rules).

## SPL Overflow Rules

When LL == 15 is read from a token, the decoder MUST read a varint
from the Extras stream and add it to LL.

When ML == 15 is read from a token, the decoder MUST read a varint
from the Extras stream and add it to ML. The actual match length is
then ML + 5.

Otherwise, the actual match length is ML + 5.

Within a sequence the LL varint, when present, precedes the ML varint
in the Extras stream.

## Sequence Execution

A SPL or PAK block decodes to the bytes produced by the following
procedure. The decoded Literals section (Literal Count bytes) is read
through a cursor that starts at its first byte, and the output starts
empty.

For each of the Sequence Count sequences, in stream order:

1. Obtain LL, the match length and the match offset, including any
   overflow varints.
2. Copy LL bytes from the literal cursor to the output and advance the
   cursor by LL.
3. Copy match-length bytes to the output, one byte at a time, each
   taken offset bytes before the current end of the output. The offset
   MAY be smaller than the match length: the copy then repeats the bytes
   it has just written.

After the last sequence, the bytes left between the literal cursor and
the end of the Literals section are copied to the output. These trailing
literals belong to no sequence; a block whose Sequence Count is 0
decodes to its literals alone.

The decoded size of the block is not stored: it is the number of bytes
this procedure produces. A decoder MUST reject as corrupt data:

- a sequence whose LL exceeds the literals left after the cursor;
- an output that would exceed the block size ([File Header](#file-header));
- a match offset greater than the number of bytes the block has produced
  so far, plus the length of the dictionary content when a dictionary is
  attached ([Pre-Trained Dictionary Support](#pre-trained-dictionary-support)). With a dictionary, an offset that reaches
  before the start of the block's output designates dictionary bytes,
  the last dictionary byte sitting immediately before the first output
  byte.

## RLE Literal Section

When Literal Encoding = 1, the Literals section is a sequence of runs,
each starting with a control byte t:

- t < 0x80: a literal run. The next t + 1 bytes (1 to 128) are copied
  to the output as is.
- t >= 0x80: a repeat run. The next byte is written (t & 0x7F) + 4
  times (4 to 131).

The runs MUST produce exactly Literal Count bytes and MUST use the
whole section. A decoder MUST reject as corrupt data a run that
overshoots Literal Count, a section that ends before reaching it, and
bytes left over once it is reached. When Literal Count is 0, the
section is empty.

## Huffman Literal Section

When Literal Encoding = 2, the Literals stream carries a length-limited
canonical Huffman code over the literal bytes. The code bits are
placed on the wire with the PivCo layout (a level-ordered Huffman
arrangement, after [\[PIVCO\]](https://marcinzukowski.github.io/pivco-huffman/paper-1.0/ph.html)): the code lengths, code bits, and
total size are those of ordinary Huffman, but the bits are grouped
by tree level rather than by symbol.

~~~
 Offset  Size  Field
 0x00    128   Code-length header (256 x 4-bit lengths, packed
               two-per-byte, low nibble first). code_len[i] in
               0 to 11; 0 means the symbol is absent.
 0x80    var   One run per emitting node of the canonical code tree,
               in breadth-first order (parents before children, left
               before right). Runs are LSB-first within bytes and
               each run is padded to a byte boundary.
~~~

### Canonical Code

Codes are length-limited at L = 11 bits, and a decoder MUST support
every length up to 11. The reference encoder emits codes longer than 8
bits only at its highest level. Symbols are ordered by (code_len, symbol) and assigned
consecutive code values in that order, starting at zero and
left-shifting by one whenever the length increases, the standard
canonical construction. The code tree is the binary trie of these
codewords read MSB-first: at depth d, bit code_len - 1 - d of a
codeword selects the left (0) or right (1) child. The Kraft equality
(see [Decoder Validation Requirements](#decoder-validation-requirements)) makes this trie complete: every
internal node has exactly two children.

### Emitting Nodes and Flat Subtrees

Both encoder and decoder derive, from the code lengths alone, the set
of flat roots. An internal node is a flat root if and only if:

1. it is not itself contained in another flat subtree (breadth-first
   order resolves this: parents are classified before children);
2. every leaf below it lies at the same relative depth D; and
3. D is at least 2.

Completeness of the trie means condition 2 implies a perfect binary
subtree of 2^D leaves. Every maximal complete subtree of depth D >= 2
is a flat root: this is a fixed rule of the format.

Every internal node that is neither a flat root nor a descendant of
one is a bitmap node. Its run holds one branch bit per symbol routed
through it, in symbol-sequence order (0 = left child, 1 = right
child). A flat root's run instead holds D packed bits per symbol
routed through it, in symbol-sequence order: bit j (bit 0 first) is
the branch taken at relative depth j below the flat root. Strict
descendants of a flat root emit no run at all; they are skipped in
the breadth-first enumeration.

### Derived Sizes

The section carries no explicit size field for any run. The root
handles Literal Count symbols; the population count of a bitmap node's
bits equals its right child's symbol count; and a flat root consuming
c symbols occupies exactly ceil(c * D / 8) bytes. Every run length is
therefore derived while walking the breadth-first order once.

### Decoder Validation Requirements

A conforming decoder MUST enforce the following constraints:

1. Every code length MUST satisfy `code_len[i]` <= 11.
2. At least one symbol MUST be present (`code_len[i]` != 0 for some
   i).
3. The Kraft sum, defined as the sum of 2^(11 - `code_len[i]`) over
   present symbols, MUST equal 2^11, except for the
   single-present-symbol degenerate case in which exactly one symbol
   has code_len = 1 and the Kraft sum equals 2^10.
4. Every node's run, whether bitmap or flat, MUST lie within the
   section payload.
5. A population count that routes symbols to an absent child MUST be
   treated as corruption.

A violation of any of the above MUST be reported as a corrupt-data
error.

An encoder MUST NOT use Literal Encoding 2 or 3 when Literal Count is
0. A decoder that meets one has no symbol to decode and MAY skip the
section without applying the checks above.

### Encoder Selection Policy

Choosing among the literal encodings is an encoder policy, not a
format rule: the reference encoder prices each candidate (RAW, RLE,
per-block Huffman, shared-table Huffman) against a per-level
decode-time premium and takes the minimum.

Three further encoder-side choices are named here only because they are
easily mistaken for wire requirements. The reference encoder nudges
fitted code lengths toward a flatter tree at levels 6-7. At levels 1-5
it may refuse matches closer than 32 bytes. It may also re-emit a match
longer than 19 bytes, which a SPL token would otherwise escape to an
Extras varint, as a chain of inline matches of at most 19 bytes at the
same offset, so that the decoder never takes that escape. By default it
does so at levels 3-5, within a cap, and only in blocks where the escape
looks poorly predicted. When asked to favor decode speed, it does so at
levels 3-7 for every such match of up to 128 bytes at an offset of at
least 32 bytes, shortest first, within a budget on the block's growth,
so that data which compresses very well keeps most of its long matches
whole. Levels 1-2 (PAK) never split. These choices change which
sequences an encoder emits, never
how they are encoded. The nudged lengths remain an ordinary canonical,
Kraft-exact code, the result is an ordinary SPL or PAK block, and none
of the choices is observable on the wire.

## Shared-Table Huffman Literal Section

Literal Encoding = 3 is valid only in archives compressed with a
dictionary (HAS_DICTIONARY set). The payload is the same Huffman section
as [Huffman Literal Section](#huffman-literal-section) with the 128-byte code-length header
OMITTED: the code lengths are taken instead from the shared literal
table carried by the .zxd dictionary ([Dictionary File Format](#dictionary-file-format)), which is
validated once, under the same rules as [Decoder Validation Requirements](#decoder-validation-requirements),
when the dictionary is attached. The section payload therefore begins
directly with the first emitting-node run.

The shared table is trained on the corpus' post-LZ literal distribution
and covers only the symbols seen during training. An encoder MUST fall
back to a per-block table (Literal Encoding = 2) or to RAW/RLE for any
block containing a literal byte that has no code in the shared table. A
decoder MUST reject a Literal Encoding = 3 section when no dictionary
table is attached ([Error Handling](#error-handling)); the archive's Dictionary ID
guarantees a matching table whenever the dictionary check has passed.

The Huffman-coded token section reuses the [Huffman Literal Section](#huffman-literal-section)
layout (Token Encoding = 2, including the inline 128-byte code-length
header) over the token byte alphabet.

# PAK Block (Type 2)

The PAK block ("PAcKed sequences") is an alternate
compressed encoding optimised for raw decompression speed. It uses
packed 32-bit sequence words rather than separated streams.

## PAK Payload Layout

~~~
+-------------------------------+
| PAK Header (12 bytes)         |
| Literals stream               |
| Sequences stream (N x 4 B)    |
| Extras stream (+ slack pad)   |
+-------------------------------+
~~~

## PAK Header

The PAK header is binary-identical to the SPL header. In a PAK block
Literal Encoding and Token Encoding MUST be 0, and a decoder MUST reject
any other value; the Literals section therefore holds raw literals and
occupies Literal Count bytes. Match-Length Encoding is written as 0 and
ignored. Offset Encoding is written as 0 and MUST be ignored by
decoders: PAK has no offset stream, and sequence words always store
16-bit offsets.

## PAK Section Descriptors

A PAK block carries no section descriptors at all. Every size
follows from the header:

- The Literals section occupies Literal Count bytes, literals being
  always RAW in a PAK block.
- The Sequences section occupies 4 * Sequence Count bytes.
- The Extras section occupies whatever payload remains, including
  any slack padding.

The literal slack rule of [Literal Section Slack](#literal-section-slack) applies unchanged: at
least 32 bytes of payload MUST follow the Literals section, and a
decoder MUST reject a block that does not satisfy it.

## Sequence Word Format

Each sequence is encoded as a 32-bit little-endian word:

~~~
Bits 31..24 : LL  (literal length, 8 bits)
Bits 23..16 : ML  (match length minus 5, 8 bits)
Bits 15..0  : Offset - 1 (16 bits, biased: decode = stored + 1)
~~~

The little-endian memory order is:

~~~
byte0 = offset low
byte1 = offset high
byte2 = ML
byte3 = LL
~~~

## PAK Overflow Rules

When LL == 255, the decoder MUST read a varint from the Extras
stream and add it to LL.

When ML == 255, the decoder MUST read a varint from the Extras
stream and add it to ML. The actual match length is then ML + 5.

Otherwise, the actual match length is ML + 5.

Within a sequence the LL varint, when present, precedes the ML varint
in the Extras stream. The sequences are then executed as in
[Sequence Execution](#sequence-execution), trailing literals included.

# SEK Block (Type 254)

The SEK block records where every data block starts and how long it is
on disk, which gives constant-time random access to any block. It sits
between the EOF block and the File Footer when, and only when, the File
Header sets HAS_SEEK_TABLE. An archive of an empty source still carries
one when the flag is set: a bare SEK block header whose Compressed
Payload Size is 0.

## SEK Layout

~~~
 Offset   Size  Field
 0x00     8     Block Header (type 254)
 0x08     8     Group 0 Anchor (u64 LE), always 16
 0x10     4     Block 0 Size (u32 LE)
 0x14     4     Block 1 Size (u32 LE)
 ...      4     ... one size per block, 64 per group
 0x110    8     Group 1 Anchor (u64 LE)
 0x118    4     Block 64 Size (u32 LE)
 ...      ...   ...
~~~

The table is a sequence of groups of 64 data blocks. A group is its
Anchor, the byte offset of its first block's header from the start of
the frame (its File Header) as a u64, followed by one u32 per block: the block's on-disk
size, that is its header, payload and trailing checksum if any. Group j
starts j x 264 bytes into the table, and only the last group MAY hold
fewer than 64 sizes. Block i starts at the Anchor of group floor(i / 64)
plus the sizes of the blocks before it in that group, so locating any
block costs one bounded read.

For N data blocks the table occupies T bytes, and the block header's
32-bit Compressed Payload Size holds T folded:

~~~
T                       = ceil(N / 64) x 8 + N x 4
Compressed Payload Size = (T XOR (T >> 32)) mod 2^32
~~~

Below 4 GiB the fold is T itself, as for every other block's payload
size; above it, all 64 bits of T take part. Decoders never read the
table length from this field: they derive N from the footer and compare
the fold of T, so the field does not bound the table.

The decompressed size of each block and N are derived from the block
size encoded in the File Header's Chunk Size Code and from the footer's
Source Size: every block decompresses to the block size except the last,
which MAY be shorter. No field holds N, so N and T MUST be computed in
64-bit arithmetic.

The table is not authenticated ([Seek Table Integrity](#seek-table-integrity)).

## Backward Reading

A decoder that accesses blocks without scanning the archive linearly MAY
use the following procedure:

1. Parse the File Footer back from the end of the input ([File Footer](#file-footer))
   and extract Source Size and Compressed Frame Size, which gives where
   the frame's File Header starts.
2. Read that File Header and derive the block size from the Chunk Size
   Code. If HAS_SEEK_TABLE is clear, the input is not seekable.
3. Compute N = ceil(Source Size / block size).
4. Compute the size of the SEK block as 8 + T ([SEK Layout](#sek-layout)).
5. Seek backward by that many bytes from the start of the footer (its
   sizes, preceded by the 8-byte Archive Digest when HAS_CHECKSUM = 1) to
   locate the SEK block header.
6. Validate that the located header is the one SEK block header N admits:
   Block Type 254, Block Flags and Reserved 0, a Compressed Payload Size
   equal to the fold of T, and its Header Checksum; and that the one valid
   EOF block header ([EOF Block (Type 255)](#eof-block-type-255)) occupies the 8 bytes before it. A
   decoder MUST reject an archive that fails this check. A decoder MAY
   defer this check to the first access of the frame's blocks.
7. Read nothing else when the archive is opened. A decoder validates a
   group when it first accesses one of its blocks, and MUST reject the
   access unless the Anchor of group 0 is 16, every Anchor lies between
   16 and the offset of the EOF block, every size lies in \[8, 8 + block
   size + checksum size\], the group ends at or before the EOF block,
   and the last group ends exactly on it.
8. When it reads a block through the table, a decoder MUST reject the
   block if its header, payload and trailing checksum do not add up to
   the block's size entry. This catches an entry pointing into the
   middle of a block, but not one moved onto another block of the same
   on-disk size. It MUST also reject the block if it decodes to a size
   other than the block size, or for the last block Source Size minus
   (N - 1) times the block size ([Decoded Block Sizes](#decoded-block-sizes)).

A block's size is always its own entry, never the gap to the next
Anchor. In a well-formed archive each group's Anchor plus its sizes
lands exactly on the next group's Anchor, or on the EOF block for the
last group. Checking the next Anchor is OPTIONAL, and refuses an intact
group when that Anchor is damaged.

Anchors are offsets from the frame's own File Header, so a frame's table
reads the same once concatenated ([Concatenated Frames](#concatenated-frames)). The frame
before ends where this one starts: a decoder repeats the procedure from
step 1 until the start of the input. Blocks and decompressed offsets then
run across the frames in order, and a block's checksum seed remains its
index within its frame.

## Sequential Reading

The File Header states what follows the EOF block, so a sequential
decoder never guesses from those bytes. Guessing would be unreliable:
the footer opens with the Archive Digest or Source Size, and about one
digest in 2^32 has the type, zero bytes and checksum of a SEK block
header.

With HAS_SEEK_TABLE = 1, a decoder reads the SEK block header and MUST
reject it unless it is, byte for byte, the one header the frame admits:
Block Type 254, Block Flags and Reserved 0, a Compressed Payload Size
equal to the fold of T, with N derived from the bytes it produced, and
its Header Checksum. It then skips T bytes, counted in 64 bits, and
reads the footer. With HAS_SEEK_TABLE = 0, the footer comes next, and a
SEK block found there MUST be rejected.

That header being fully determined, a decoder MAY check its bytes as
they arrive: a differing byte is corrupt data, a matching but short
prefix a truncation. With zero reserved bytes, a footer shorter than 8
bytes behind a flag that lies never matches its start, so it reads as
corrupt data, never as a truncated table.

# EOF Block (Type 255)

The EOF block marks the end of the data block stream.

A conforming EOF block:

- MUST have an 8-byte block header in its one valid form: Block
  Type 255, Block Flags, Reserved and Compressed Payload Size all 0,
  and its Header Checksum. Decoders MUST reject any other.
- MUST NOT carry a payload.
- MUST NOT be followed by a trailing 4-byte checksum, regardless of
  the HAS_CHECKSUM flag.

Immediately after the EOF block header, the encoder MUST emit the SEK
block followed by the File Footer when HAS_SEEK_TABLE = 1, or the File
Footer alone when HAS_SEEK_TABLE = 0.

# Prefix Varint Encoding

ZXC Extras streams use a prefix-length variable-length integer
encoding. The total length is signalled in unary form in the high
bits of the first byte, so it is known from that byte alone and
every following byte carries eight payload bits. This differs from
LEB128, which spends a continuation bit in each byte and reveals the
length only as the value is scanned. The scheme is generalisable to
any number of bytes by extending the prefix-length table below.

| First-byte prefix | Total bytes | Payload bits | Version 9 |
|-------------------|------------:|-------------:|-----------|
| 0xxxxxxx          |      1      |      7       | accepted  |
| 10xxxxxx          |      2      |     14       | accepted  |
| 110xxxxx          |      3      |     21       | accepted  |
| 1110xxxx          |      4      |     28       | rejected  |
| 11110xxx          |      5      |     35       | rejected  |

The 4- and 5-byte forms are listed to define the scheme; Format
Version 9 caps encodings at three bytes and a decoder MUST reject
the other two ([Length Cap](#length-cap)).

The first byte's payload bits, those below its unary prefix, are
the least significant bits of the value, and each following byte
contributes the next eight bits up. Writing b0, b1, b2 for the
bytes in stream order, the accepted forms decode as:

~~~
1 byte:   value = b0
2 bytes:  value = (b0 AND 0x3F) OR (b1 << 6)
3 bytes:  value = (b0 AND 0x1F) OR (b1 << 5) OR (b2 << 13)
~~~

For example, the two bytes AC 04 decode as the 2-byte form:
(0xAC AND 0x3F) OR (0x04 << 6) = 44 + 256 = 300. The three bytes
C3 35 0C decode as the 3-byte form: (0xC3 AND 0x1F) OR (0x35 << 5)
OR (0x0C << 13) = 3 + 1696 + 98304 = 100003.

## Length Cap

A decoder MUST be parameterised by a maximum varint length L_MAX
(in bytes) and reject any encoding whose first byte signals a
total length greater than L_MAX.

For Format Version 9, L_MAX is **3** (21-bit payload). The maximum
legitimate decoded value is therefore (2^21 - 1) = 2,097,151: one
less than the largest block size a Chunk Size Code can select
(2 MiB at code 21, [File Header](#file-header)), and so the largest overflow
value that can appear.

A conforming decoder:

- MUST reject a first byte whose prefix signals 4 or 5 bytes
  (high nibble 0xE.. or 0xF..).
- MUST treat such an encoding as a fatal format error
  (see [Error Handling](#error-handling)).

A conforming encoder:

- MUST emit each value in its shortest form: 1 byte below 2^7, 2 bytes
  below 2^14, 3 bytes otherwise.
- MUST NOT emit a varint encoding longer than 3 bytes.
- MUST NOT emit a value greater than (2^21 - 1).

A decoder is not required to reject a value written on more bytes than
it needs: the 2- and 3-byte forms decode whatever value they carry.

Future format versions MAY raise L_MAX (and correspondingly the
per-block size limit) without breaking the encoding scheme; the
1- to 3-byte forms remain bit-compatible across versions.

# Checksums and Integrity

## Header Checksums

The File Header carries a 16-bit checksum at offset 0x0E..0x0F
([File Header](#file-header)); every block header carries an 8-bit checksum at
offset 0x07 ([Block Container](#block-container)). They are computed differently because
they are checked at different rates: the block checksum runs once per
block, on the decode path, and must cost almost nothing, while the file
checksum runs once per archive and can afford a stronger guarantee. All
arithmetic below is on unsigned 64-bit integers modulo 2^64, and all
shifts are logical.

### Block Header Checksum

The 8-bit block header checksum takes the 8 header bytes as a single
little-endian 64-bit integer v, with the checksum byte at offset 0x07
treated as zero, multiplies, and keeps the top byte:

~~~
h = (v XOR 0x9E3779B97F4A7C15) * 0x9E3779B97F4A7C15
checksum8 = h >> 56
~~~

The checksum MUST be taken from the top of the product. The low bits of
a product depend only on the low bits of its input, so a checksum taken
from the bottom would ignore most of the header, while the top byte
depends on every input bit.

Every single-bit error is detected by construction. Flipping bit i of v
moves the product by exactly plus or minus the constant shifted left by
i, and no such shift over the 56 covered bits leaves 0x00 or 0xFF in the
top byte, so the carry cannot absorb the difference. Errors of two or
more bits are detected with better than the 1/256 odds of a random
function, but not by construction. The XOR with the constant before
multiplying keeps an all-zero header from hashing to zero.

### File Header Checksum

The 16-bit File Header checksum takes the 16 header bytes as two
little-endian 64-bit integers, v1 at offset 0x00 and v2 at offset 0x08,
with the two checksum bytes at 0x0E..0x0F treated as zero. The two
halves are chained, not summed: the first is mixed, and the second is
added to the result and mixed again:

~~~
h = (v1 XOR 0xD2D84A61D2D84A61) * 0xD2D84A61D2D84A61
h = (h + v2 + 0x9E3779B97F4A7C15) * 0x9E3779B97F4A7C15
checksum16 = h >> 48
~~~

With two independent products summed, a bit in each half could shift the
two products by amounts whose top 16 bits cancel whatever the header
holds, a structural blind spot for two-bit errors. In the chain every
flip still shifts the result by an exact amount, but the two halves no
longer meet as equals, and the constants are chosen so that no
single-bit or two-bit error can leave the top 16 bits unchanged,
whatever the header holds. The order of the constants is significant:
0xD2D84A61D2D84A61 MUST be the inner constant and 0x9E3779B97F4A7C15 the
outer one; swapped, two-bit cancellations reappear. Beyond two bits,
errors go undetected at the 1/65536 rate of a random function.

The same function protects the dictionary file header ([Dictionary File Format](#dictionary-file-format)).

These checksums protect metadata and navigation fields. A conforming
decoder MUST validate both before relying on any other field of the
corresponding header.

## Per-Block Checksum

When the File Header has HAS_CHECKSUM = 1:

- Every data block (RAW, SPL, PAK) MUST carry a 4-byte trailing
  checksum.
- The checksum input is the block's decompressed bytes, excluding any
  dictionary prefix ([Pre-Trained Dictionary Support](#pre-trained-dictionary-support)). For a RAW block these are its
  payload bytes.
- The seed is the block's zero-based position among its frame's data
  blocks, as a 64-bit value ([Concatenated Frames](#concatenated-frames)). A block encoded on its own, outside any
  file, uses seed 0.
- The algorithm identifier 0 denotes fold32 ([Per-Block Checksum](#per-block-checksum)) of RapidHash
  [\[RAPIDHASH\]](https://github.com/Nicoshev/rapidhash/tree/rapidhash_v3) computed over that input with that seed.

The 32-bit fold of a 64-bit hash h is defined as:

~~~
fold32(h) = (h XOR (h >> 32)) AND 0xFFFFFFFF
~~~

Wherever this document refers to RapidHash, implementations MUST use
the full rapidhash function of version 3 [\[RAPIDHASH\]](https://github.com/Nicoshev/rapidhash/tree/rapidhash_v3), as published
under the tag rapidhash_v3 (rapidhash_withSeed in its C header), with
the function's default secret; the seed is 0 unless a seed is stated
explicitly. The Micro and Nano variants of version 3 and the other
versions of the function produce different digests and are not
interoperable.

The seed binds a block to its position: a block moved elsewhere in its
frame fails its own check, including under a range read through the seek
table, which sees only the blocks it touches.

A decoder therefore verifies a block after decoding it, and a corrupted
block is reported as whatever error the decoder encounters first. In
exchange the checksum covers the whole pipeline: it also detects a wrong
dictionary accepted through a Dictionary ID collision, an encoder or
decoder defect, and a divergence between implementations, none of which
alter the compressed bytes.

## Archive Digest

When HAS_CHECKSUM = 1, the File Footer opens with an 8-byte Archive
Digest, before the sizes. It is an ordered 64-bit fold of the checksums of all
data blocks, in stream order, where c is the 4-byte value stored after a
block, widened to 64 bits:

~~~
digest = 0
for each data block checksum c (in stream order):
    x      = (c + 1) * 0x9E3779B97F4A7C15
    digest = mix(digest XOR x, 0x2545F4914F6CDD1D)

mix(a, b):
    p = a * b                 (full 128-bit product)
    return (p mod 2^64) XOR (p >> 64)
~~~

The digest identifies the archive as a whole: two archives of the same
content at the same block size share it, and any block reordered,
dropped, or altered changes it. A decoder that verifies checksums MUST
compare it at the end of a full decode. A range read through the seek
table cannot verify it, since it does not see every block.

# File Footer

The File Footer is mandatory and ends the frame. It follows the EOF
block header, or the SEK block when HAS_SEEK_TABLE = 1.

~~~
 Size       Field
 8          Archive Digest (only when HAS_CHECKSUM = 1)
 ss_bytes   Source Size (LE, ss_bytes = 1..8)
 cfs_bytes  Compressed Frame Size (LE, cfs_bytes = 1..8)
 1          Size Lengths = (ss_bytes - 1) | (cfs_bytes - 1) << 4
            (bits 3 and 7 RESERVED, 0)
~~~

- **Archive Digest**: The fold of the per-block checksums defined in [Archive Digest](#archive-digest).
  Present if and only if HAS_CHECKSUM = 1.

- **Source Size**: The total uncompressed size of the frame, in bytes. After decoding,
  a conforming decoder MUST verify that its produced output size
  matches this value.

- **Compressed Frame Size**: The size of the whole frame in bytes, from its Magic to Size Lengths
  included.

- **Size Lengths**: The frame's last byte. Its low nibble holds ss_bytes - 1, the number
  of bytes of Source Size less one, and its high nibble cfs_bytes - 1,
  the same for Compressed Frame Size.

Each size MUST be written on the fewest bytes that hold it (0 takes one
byte), and a decoder MUST reject any other length or a non-zero reserved
bit of Size Lengths: a frame has exactly one valid footer. Compressed
Frame Size counts its own bytes; cfs_bytes is the smallest count for
which the total it yields fits in cfs_bytes bytes, which is unique. The footer is 3 to 17 bytes
long, plus 8 with the Archive Digest.

Reading back from the end (the seekable reader, size queries), Size
Lengths gives ss_bytes and cfs_bytes, so the two sizes are found without
the File Header; Compressed Frame Size then gives the offset of the
frame's File Header, and with HAS_CHECKSUM = 1 the Archive Digest sits
right before the sizes.

Reading forward (sequential decoders), a decoder knows the bytes it
produced and the offset the footer starts at, so it computes the one
footer the frame implies and compares it byte for byte, the Archive
Digest aside; it reads no byte past Size Lengths.

For example, 10 000 000 source bytes compressed to a 3 000 000-byte
prefix without checksums end with 80 96 98 | C7 C6 2D | 22: Source Size
0x989680 on 3 bytes, Compressed Frame Size 3 000 007 on 3, Size
Lengths = 0x22.

# Pre-Trained Dictionary Support

ZXC defines an OPTIONAL pre-trained dictionary mechanism that
improves the compression ratio of small, mutually similar payloads
(for example JSON API responses, game assets, or structured log
records) by prefilling the LZ77 sliding window at the start of each
block.

A dictionary is a standalone file, conventionally carrying the .zxd
extension ([Dictionary File Format](#dictionary-file-format)), referenced from a ZXC archive by a
32-bit identifier stored in the File Header
([File Header Encoding](#file-header-encoding)). Dictionary support is purely
additive: an archive compressed without a dictionary is bit-identical
to one produced by an encoder that has no dictionary support. A
decoder without dictionary support MUST reject an archive that sets
HAS_DICTIONARY, as it would a missing dictionary
([Error Handling](#error-handling)).

## Mechanism

A dictionary contains raw byte content of at most 65535 bytes,
bounded by the 64 KiB LZ77 sliding window. At compression time the
dictionary is logically prepended to each block's input, seeding the
match finder so that it MAY reference dictionary content from the
first byte of the block. At decompression time the dictionary is
prepended to the output buffer, so that match copies referencing
dictionary bytes resolve by ordinary pointer arithmetic.

Because every block is independently decodable, the dictionary
prefill is applied per block. This preserves the constant-time
random access property of [SEK Block (Type 254)](#sek-block-type-254): a decoder loads the
dictionary once and then decodes any block in isolation.

## File Header Encoding

When the HAS_DICTIONARY flag (Flags bit 6, 0x40; see
[File Header](#file-header)) is set, the four reserved bytes at offsets
0x07..0x0A of the File Header carry the Dictionary ID as a u32 in
little-endian order, and the remaining reserved bytes at offsets
0x0B..0x0D are zero.

A decoder processing an archive whose File Header has HAS_DICTIONARY
set MUST:

1. Verify that a dictionary has been supplied by the caller. If not,
   it MUST reject the archive (dictionary required; see
   [Error Handling](#error-handling)).
2. Verify that the identifier of the supplied dictionary equals the
   Dictionary ID in the File Header. If not, it MUST reject the
   archive (dictionary mismatch). The identifier binds both the
   dictionary content and its shared literal table ([Dictionary File Format](#dictionary-file-format)),
   so a matching Dictionary ID identifies, short of a 32-bit collision
   (see below), the (content, table) pair required to decode Literal
   Encoding = 3 literal sections
   ([Shared-Table Huffman Literal Section](#shared-table-huffman-literal-section)).

The identifier of a dictionary that carries a shared literal table
is defined in [Dictionary File Format](#dictionary-file-format). A dictionary supplied without one,
which a .zxd file cannot express and which therefore reaches the
decoder only through an in-memory interface, is identified by its
content alone:

~~~
Dictionary ID = fold32(rapidhash(content))
~~~

The HAS_DICTIONARY flag alone tells whether an archive requires a
dictionary. Every 32-bit value is a valid Dictionary ID, 0 included:
a decoder MUST NOT read a Dictionary ID of 0 as the absence of a
dictionary, and an encoder that compresses against a dictionary MUST
set HAS_DICTIONARY whatever the identifier.

Blocks compressed against a dictionary contain match offsets that
reference dictionary content, so decoding them without the dictionary
produces incorrect output.
When checksums are enabled, the per-block checksums
([Per-Block Checksum](#per-block-checksum)) detect this divergence, because they cover the
decompressed bytes. They also cover the residual risk of a 32-bit
Dictionary ID collision, where the header check passes on the wrong
dictionary. An encoder that uses a dictionary SHOULD therefore also
enable checksums.

## Dictionary File Format

A dictionary is stored as a standalone file consisting of a 16-byte
header, the raw dictionary content, and a mandatory 128-byte shared
literal Huffman table:

~~~
 Offset  Size  Field
 0x00    4     Magic
 0x04    1     Dictionary Format Version
 0x05    1     Flags
 0x06    2     Content Size
 0x08    4     Dictionary ID
 0x0C    2     Reserved
 0x0E    2     Header Checksum
 0x10    N     Dictionary Content
 0x10+N  128   Shared Literal Huffman Table
~~~

- **Magic (u32)**: MUST be 0x9CB0D1C7. Stored little-endian, the on-disk byte
  sequence is C7 D1 B0 9C. It shares the 0x9CB0 family prefix with
  the ZXC archive magic ([File Header](#file-header)); an implementation MUST
  compare the full 32-bit value to distinguish the two file types.

- **Dictionary Format Version (u8)**: The dictionary file format version. This document specifies version 2.
  Version 2 is frozen with Format Version 9: a loader that implements
  dictionary format version M accepts 2 to M and MUST reject any other
  version as unsupported. Version 1 dictionaries were
  signed with the header checksum of Format Version 8, not the one of
  [Header Checksums](#header-checksums), so they are rejected on this byte before the
  checksum is compared. The dictionary format version is independent of
  the archive Format Version.

- **Flags (u8)**: Bits 0..3 encode the checksum algorithm identifier, matching the
  Flags field of the ZXC File Header; value 0 denotes the
  RapidHash-based folding [\[RAPIDHASH\]](https://github.com/Nicoshev/rapidhash/tree/rapidhash_v3). Bits 4..7 are RESERVED;
  encoders MUST set them to zero. A loader MUST reject any other
  identifier or a reserved bit set.

- **Content Size (u16)**: The length in bytes of the dictionary content that follows the
  header. MUST be from 1 to 65535 inclusive.

- **Dictionary ID (u32)**: A deterministic 32-bit identifier that binds the (content, table)
  pair. It is computed as fold32 ([Per-Block Checksum](#per-block-checksum)) of the seeded RapidHash
  [\[RAPIDHASH\]](https://github.com/Nicoshev/rapidhash/tree/rapidhash_v3) of the 128-byte Shared Literal Huffman Table, seeded
  with fold32 of the RapidHash of the Dictionary Content, so that
  each byte is hashed exactly once. It MUST equal the Dictionary ID
  stored in the File Header of any ZXC archive compressed with this
  dictionary. Every value is valid, 0 included
  ([File Header Encoding](#file-header-encoding)).

- **Reserved**: 2 bytes. Encoders MUST set these to zero; a loader MUST reject a
  non-zero value.

- **Header Checksum (u16)**: The 16-bit header checksum of [Header Checksums](#header-checksums), computed over
  the 16-byte header with the two bytes at 0x0E..0x0F treated as
  zero.

- **Dictionary Content**: Content Size raw bytes that prefill the LZ77 window. The content
  is not compressed.

- **Shared Literal Huffman Table**: A fixed 128-byte block of 256 4-bit code lengths, packed
  two-per-byte (low nibble first) using the same layout as the
  code-length header of [Huffman Literal Section](#huffman-literal-section). It is ALWAYS
  present, immediately following the Dictionary Content. The code
  lengths are trained on the corpus' post-LZ literal distribution
  and drive the Literal Encoding = 3 literal sections
  ([Shared-Table Huffman Literal Section](#shared-table-huffman-literal-section)); symbols absent from the
  training distribution carry length 0.

A dictionary whose content size exceeds 65535 bytes cannot be
represented by this format and MUST be rejected when the dictionary
is loaded.

## Dictionary Training

A dictionary is produced by analysing a corpus of representative
samples and selecting byte segments that maximise LZ77 match
coverage. The reference implementation places the most frequently
matched segments at the end of the dictionary, so that they yield
the shortest match offsets (closest to the start of the block in the
virtual window). Training additionally builds the shared literal
Huffman table from the post-LZ literal distribution observed while
compressing the corpus against the trained content. Both procedures
are encoder concerns and do not affect the on-disk format; any file
that satisfies [Dictionary File Format](#dictionary-file-format) is a conforming dictionary.

## Naming and Lookup Conventions

The .zxd extension is a tooling convention only. A dictionary file
is identified by its magic word at offset 0x00, never by its
extension, and the extension does not affect any bytes on the wire.
The reference CLI applies the following conventions:

- Training writes the dictionary as `dictionary_<dict_id>.zxd`, where
  `<dict_id>` is the lowercase eight-digit hexadecimal form of the
  Dictionary ID. Embedding it in the file name keeps the name
  unique per dictionary and easy to match against the value reported
  by archive-inspection tooling.
- A dictionary is never located automatically at decompression time.
  An archive compressed with a dictionary MUST be decompressed by
  supplying that dictionary explicitly. Absent it, decompression
  fails because a dictionary is required; supplied with the wrong
  dictionary, it fails because the Dictionary ID does not match.

# Decoder Operation

A conforming decoder SHOULD process a ZXC stream according to the
following procedure:

1. Read the 16-byte File Header. Validate the Magic, Format
   Version, Chunk Size Code, and Header Checksum. If the HAS_DICTIONARY
   flag is set, validate the supplied dictionary against the
   Dictionary ID ([File Header Encoding](#file-header-encoding)).
2. Loop over blocks:

   a. Read the 8-byte block header. Validate the Header Checksum.
   b. If the block is the EOF block, require its one valid form
      ([EOF Block (Type 255)](#eof-block-type-255)) and exit the loop.
   c. Validate Compressed Payload Size against the block size
      ([Block Container](#block-container)), then read that many bytes of payload.
   d. Decode the payload according to the Block Type
      ([RAW Block (Type 0)](#raw-block-type-0), [SPL Block (Type 1)](#spl-block-type-1), [PAK Block (Type 2)](#pak-block-type-2)).
   e. If HAS_CHECKSUM = 1, read the 4-byte trailing checksum, verify it
      against the decoded bytes seeded with the block's position
      ([Per-Block Checksum](#per-block-checksum)), and fold it into the Archive Digest
      ([Archive Digest](#archive-digest)).

3. If HAS_SEEK_TABLE = 1, read the SEK block header, require the one
   header [SEK Block (Type 254)](#sek-block-type-254) derives from the produced output, and skip the
   table. If HAS_SEEK_TABLE = 0, the footer follows the EOF block
   directly.
4. Compute the File Footer the frame implies from the produced output
   size and the bytes read so far ([File Footer](#file-footer)), read exactly that
   many bytes, and require them to match, the Archive Digest aside. If
   HAS_CHECKSUM = 1 and checksums are being verified, verify that the
   recomputed digest matches the footer's Archive Digest.
5. Read the next 4 bytes and follow [Concatenated Frames](#concatenated-frames): the end of
   the input completes decoding, the Magic starts another frame at
   step 1, anything else is rejected.

A decoder MUST NOT return successfully if any of the validation
steps above fail. In particular, exhausting the input before reaching
an EOF block is a failure: a forged Compressed Payload Size can step
over the EOF marker, and the resulting short output MUST NOT be
reported as success.

# Versioning Policy

## Format Version Field

The Format Version is a single byte at offset 0x04 of the File
Header. Version 9 is frozen as of version 1.0.0 of the reference
implementation: later versions are added alongside it and never
change how a version 9 archive is read. Compatibility follows the
Format Version, not the release number: an implementation that
implements version N, such as a patch release on an older line,
rejects archives of any later version ([Compatibility Rules](#compatibility-rules)).

## Version Bump Criteria

Any change a decoder must understand in order to parse an archive
correctly requires a version bump:

| Change class                             | Action       | Example                         |
|------------------------------------------|--------------|---------------------------------|
| New block type added                     | Version bump | Adding a hypothetical GLR block |
| Reserved field or flag bit given meaning | Version bump | Defining a reserved flag bit    |
| Existing block encoding changed          | Version bump | Changing SPL token layout       |
| Header or footer layout changed          | Version bump | Resizing the File Header        |
| Checksum algorithm changed               | Version bump | Replacing RapidHash             |

## Compatibility Rules

- **Version compatibility**: A decoder that implements version N MUST accept every version from
  9 to N, reading each archive by the rules of the version it
  declares, and MUST reject any version above N and any version below
  9, which predate this document. Because block-type numbering and
  payload layouts may change between versions, a decoder MUST NOT
  interpret an archive under the rules of another version.

- **Frameless blocks**: A block stored without a File Header declares no Format Version,
  so its block header identifies it. A frameless block whose Block
  Flags and Reserved bytes are both 0 is a version 9 block, in every
  later version. A later version MUST mark its frameless blocks with
  a non-zero Reserved byte, which version 9 decoders reject
  ([Block Header Semantics](#block-header-semantics)).

- **Unknown block types**: A decoder MUST reject any block whose type is not defined for the
  archive's Format Version. The block-type set is fixed per version;
  introducing a new type is a version bump. Decoders MUST NOT skip
  unknown blocks: silently advancing past unrecognised data is
  unsafe.

- **Reserved fields**: All reserved bytes and flag bits MUST be written as zero by
  encoders. Assigning a reserved field any meaning is a version
  bump, never a same-version extension. A decoder MUST reject a File
  Header that sets Flags bit 4 or a reserved byte ([File Header](#file-header)),
  a block header whose Block Flags or Reserved byte is non-zero,
  whatever the block type ([Block Header Semantics](#block-header-semantics)), and a File
  Footer whose Size Lengths byte has bit 3 or 7 set ([File Footer](#file-footer)); a
  dictionary loader MUST reject a dictionary header with non-zero
  reserved Flags bits or Reserved bytes ([Dictionary File Format](#dictionary-file-format)).
  The SPL and PAK sub-header fields written as 0 and ignored on
  decode (Match Length Encoding, PAK Offset Encoding) are the
  exception.

## Minimum Conforming Decoder

A minimum conforming decoder for Format Version 9 MUST support:

- File header parsing and checksum validation.
- RAW blocks (type 0): passthrough copy.
- SPL blocks (type 1): full LZ decoding with extras varints,
  including the Huffman entropy sections ([Huffman Literal Section](#huffman-literal-section),
  PivCo layout) with code lengths up to 11 bits.
- PAK blocks (type 2): full LZ decoding with extras varints.
- EOF block (type 255): stream termination.
- SEK block (type 254): header check and table skip when
  HAS_SEEK_TABLE = 1 ([SEK Block (Type 254)](#sek-block-type-254)).
- File footer validation: sizes, lengths and Size Lengths ([File Footer](#file-footer)).
- Concatenated frames ([Concatenated Frames](#concatenated-frames)).

Because an archive can encode both literals and tokens with the
Huffman/PivCo layout, support for [Huffman Literal Section](#huffman-literal-section) is
REQUIRED. Dictionary support ([Pre-Trained Dictionary Support](#pre-trained-dictionary-support)) is OPTIONAL. Verification
of the per-block checksums ([Per-Block Checksum](#per-block-checksum)) and of the Archive
Digest ([Archive Digest](#archive-digest)) is RECOMMENDED but not REQUIRED; a decoder
that does not verify them still reads and skips those bytes.

# Error Handling

## Error Classes

A conforming decoder MUST detect and handle the following error
conditions, the two marked "if verifying" only when it verifies
checksums ([Minimum Conforming Decoder](#minimum-conforming-decoder)). The recommended behaviour
for each is specified below; all errors in the table are fatal by
default.

| Error                                  | Detection point             | Required behaviour                              |
|----------------------------------------|-----------------------------|-------------------------------------------------|
| Bad magic                              | File header offset 0x00     | Reject immediately. Not a ZXC file.             |
| Unsupported version                    | File header offset 0x04     | Reject immediately.                             |
| File header checksum mismatch          | File header offset 0x0E     | Reject. Header is corrupt or truncated.         |
| File header reserved bit or byte set   | File header offsets 0x06-0x0D | Reject. Flags bit 4, a non-zero checksum algorithm identifier, or a byte of 0x07..0x0D outside the Dictionary ID ([File Header](#file-header)). |
| Invalid chunk size code                | File header offset 0x05     | Reject. Code outside the valid range \[12..21\].  |
| Block header checksum mismatch         | Block header offset 0x07    | Reject block. Stream is corrupt.                |
| Block Flags or Reserved non-zero       | Block header offsets 0x01-0x02 | Reject. No flag is defined and the reserved byte has no meaning in this version ([Block Header Semantics](#block-header-semantics), [Compatibility Rules](#compatibility-rules)). |
| Unknown block type                     | Block header offset 0x00    | Reject. Type not defined for this version.      |
| Block payload truncated                | During payload read         | Reject. Unexpected end of stream.               |
| Block checksum mismatch                | Trailing checksum, after decoding | Reject block (if verifying). Wrong decoded bytes: corrupt payload, wrong dictionary, or block out of place. |
| EOF block header not in its one form   | EOF block header            | Reject. Non-zero Compressed Payload Size, Block Flags or Reserved ([EOF Block (Type 255)](#eof-block-type-255)). |
| Data block payload above the block size | Block header offset 0x03    | Reject. A data block never compresses past its own content. |
| Block loop ends without an EOF block   | End of the block loop       | Reject. A forged size can step over the EOF marker.         |
| Seek-table flag disagrees with the tail | Between EOF block and footer | Reject. HAS_SEEK_TABLE = 1 without the SEK block header [SEK Block (Type 254)](#sek-block-type-254) derives (Block Flags and Reserved 0), or a SEK block with HAS_SEEK_TABLE = 0. |
| Seek-table group inconsistent          | SEK payload                 | Reject. A size outside one block, an Anchor outside the data area, or a group not ending where required ([SEK Block (Type 254)](#sek-block-type-254)). |
| Block disagrees with its seek entry    | Block header, on seek access | Reject. The entry is not the block's header, payload and checksum size ([SEK Block (Type 254)](#sek-block-type-254)). |
| Footer mismatch                        | File footer, after the digest | Reject. Sizes or Size Lengths are not the ones the frame implies: wrong output size, wrong frame size, a non-minimal length or a reserved bit set ([File Footer](#file-footer)). |
| Archive Digest mismatch                | File footer, first 8 bytes  | Reject (if verifying). Blocks reordered, dropped, or altered ([Archive Digest](#archive-digest)). |
| Bytes after a footer that open no frame | After the File Footer      | Reject. Not the Magic, or 1 to 3 trailing bytes ([Concatenated Frames](#concatenated-frames)). |
| Decompressed output exceeds block size | During LZ decode            | Reject. Corrupt or malicious payload ([Sequence Execution](#sequence-execution)). |
| Match offset out of bounds             | During LZ copy              | Reject. Offset reaches before the block's output and its dictionary prefix ([Sequence Execution](#sequence-execution)). |
| Varint exceeds L_MAX (3 bytes)         | Extras stream               | Reject. See [Length Cap](#length-cap). Overflow or corrupt extras data.   |
| Dictionary required but not supplied   | File header offset 0x06     | Reject. HAS_DICTIONARY set and no dictionary, or no dictionary support; see [File Header Encoding](#file-header-encoding). |
| Dictionary ID mismatch                 | File header offset 0x07     | Reject. Supplied dictionary does not match the Dictionary ID.  |

## Severity Levels

- **Fatal**: The decoder MUST stop processing and report an error. All errors
  in the table above are fatal by default.

- **Warning**: No warning-class condition is defined by this document. Future
  revisions MAY introduce non-fatal conditions (for example,
  unknown flag bits set in RESERVED positions).

## Partial Output

When a fatal error occurs mid-stream, a conforming decoder SHOULD:

1. Stop producing output immediately.
2. Report the specific error condition.
3. Not return partially decompressed data as a valid result.

A decoder MUST signal the error to its caller and cease writing to
the output.

## Decoder Hardening Recommendations

Decoders that process untrusted input (for example, network data or
user uploads) SHOULD additionally:

- Validate all header checksums before processing any payload.
- Enforce a maximum allocation limit derived from Compressed Payload
  Size and the chunk size code.
- Reject any data block whose Compressed Payload Size exceeds the
  block size ([Block Container](#block-container)).
- Use bounded memory copies. Decoded lengths MUST NOT be trusted without
  cross-checking against the output buffer capacity.

# Security Considerations

ZXC is a lossless compression format. Like any binary format that
will be parsed from untrusted sources, a faulty or malicious ZXC
stream can be crafted to attempt to exploit a decoder. The
following considerations apply.

## Decompression Bomb Resistance

The per-block decompressed size is bounded by the Chunk Size Code
in the File Header, which is constrained to the range
\[4 KiB, 2 MiB\]. A decoder MUST enforce this bound while decoding.
A decoder SHOULD additionally enforce an external bound on the
total decompressed size (for example, derived from
Source Size) before allocating large output buffers.

## Memory Safety in LZ Decoding

The LZ decoders for SPL and PAK MUST validate that every match
reference stays within the bytes the block has already produced,
extended by the dictionary content when a dictionary is attached. An
offset reaching further back MUST be rejected as corrupt data
([Sequence Execution](#sequence-execution)).

## Integer Overflow

All length and size fields are bounded by their on-wire types. A
decoder MUST perform arithmetic on these fields using types large
enough to represent the result without overflow, and MUST treat any
arithmetic overflow as a fatal error.

## Checksum Strength

The 8-bit and 16-bit header checksums, the 32-bit per-block checksum,
and the 64-bit Archive Digest defined in this document are designed for
the detection of accidental corruption only. They are NOT cryptographic.
A ZXC archive MUST NOT be used as the sole integrity mechanism against
an adversary capable of modifying the archive.

Applications requiring authentication SHOULD wrap or sign the ZXC
archive using a separate cryptographic mechanism such as an
authenticated encryption scheme [\[RFC5116\]](https://www.rfc-editor.org/rfc/rfc5116).

## Seek Table Integrity

The seek table ([SEK Block (Type 254)](#sek-block-type-254)) is not authenticated. Its bounds checks
reject damaged entries, but a table rewritten consistently can point a
block index at another well-formed block of the same on-disk size, whose
bytes a range read then returns without error; any seek index checked
only against itself shares this weakness. Only the per-block checksum,
seeded with the block's position ([Per-Block Checksum](#per-block-checksum)), binds a block
to its index. Like every checksum in this document it guards against
accident, not against an adversary ([Checksum Strength](#checksum-strength)).

## Reserved Fields

A decoder that follows [Compatibility Rules](#compatibility-rules) rejects non-zero
values in RESERVED bytes and flag bits, so a forged header with a
recomputed checksum does not pass on a reserved field. Encoder
authors MUST NOT write anything but zero there; future revisions of
this document MAY assign meaning to any RESERVED field.

## Side Channels

Decoding time and memory access patterns depend on the compressed
data, as with any LZ77 and Huffman decoder, and the compressed size
depends on the content. Implementers processing secrets through a ZXC
encoder or decoder SHOULD perform their own side-channel analysis and
consider constant-time alternatives where required.

# IANA Considerations

This document requests the following actions from IANA.

## Media Type Registration

The following media type registration is requested for ZXC streams,
following the procedures of [\[RFC6838\]](https://www.rfc-editor.org/rfc/rfc6838).

- **Type name**: application

- **Subtype name**: zxc

- **Required parameters**: N/A

- **Optional parameters**: N/A

- **Encoding considerations**: binary

- **Security considerations**: See [Security Considerations](#security-considerations).

- **Interoperability considerations**: See this document.

- **Published specification**: This document.

- **Applications which use this media type**: File compression and archival.

- **Fragment identifier considerations**: N/A

<!--rfc ^ -->

- **Additional information**:

  - **Deprecated alias names for this type**: N/A

  - **Magic number(s)**: The first four bytes of a ZXC stream are F5 2E B0 9C
    (little-endian encoding of 0x9CB02EF5).

  - **File extension(s)**: .zxc

  - **Macintosh file type code(s)**: N/A
<!--rfc {: newline="true"} -->

<!--rfc ^ -->

- **Person & email address to contact for further information**: Bertrand Lebonnois \<zxc.codec@gmail.com\>

- **Intended usage**: COMMON

- **Restrictions on usage**: N/A

- **Author**: Bertrand Lebonnois

- **Change controller**: Bertrand Lebonnois

- **Provisional registration**: No

## File Extension

The conventional file extension for a ZXC archive is .zxc. A companion
pre-trained dictionary file ([Dictionary File Format](#dictionary-file-format)) uses .zxd. Both are tooling
conventions: a file of either kind is identified by its magic word
rather than by its name ([Naming and Lookup Conventions](#naming-and-lookup-conventions)).

## Registries

This document creates no registry. The Block Type values of
[Block Container](#block-container) are fixed per Format Version, and assigning a new
one is a version bump ([Versioning Policy](#versioning-policy)), made by a revision of this
specification.

<!--rfc --- back -->

# Worked Example

This section is non-normative.

The following example was produced by the reference encoder from a
10-byte input ("Hello ZXC\\n") using the equivalent of:

~~~
zxc -z -C -1 sample.txt
~~~

The resulting archive is 57 bytes.

## Hexdump

~~~
00000000: F5 2E B0 9C 09 13 80 00 00 00 00 00 00 00 6D 86
00000010: 00 00 00 0A 00 00 00 A0 48 65 6C 6C 6F 20 5A 58
00000020: 43 0A 90 BB A1 75 FF 00 00 00 00 00 00 83 BD 8A
00000030: 9E 74 2A A2 9A B6 0A 39 00
~~~

## File Header (offset 0x00, 16 bytes)

~~~
F5 2E B0 9C | 09 | 13 | 80 | 00 00 00 00 00 00 00 | 6D 86
~~~

- F5 2E B0 9C decodes to Magic = 0x9CB02EF5.
- 09 means Format Version 9.
- 13 means Chunk Size Code 19 (2^19 = 524288 bytes = 512 KiB).
- 80 means HAS_CHECKSUM = 1, algorithm id 0.
- Seven RESERVED zero bytes.
- 6D 86 is the Header Checksum (LE value 0x866D).

## Data Block 0 (RAW, offset 0x10)

Block header:

~~~
00 | 00 | 00 | 0A 00 00 00 | A0
~~~

- Type 00 (RAW), flags 00, reserved 00.
- Compressed Payload Size = 10.
- Header Checksum = 0xA0.

Payload at offset 0x18..0x21:

~~~
48 65 6C 6C 6F 20 5A 58 43 0A   (ASCII "Hello ZXC\n")
~~~

Trailing checksum at 0x22..0x25:

~~~
90 BB A1 75   (LE = 0x75A1BB90)
~~~

This is a RAW block, so its payload already is the decompressed data:
the checksum input of [Per-Block Checksum](#per-block-checksum) is these same ten bytes,
seeded with the block's position, 0.

## EOF Block (offset 0x26, 8 bytes)

~~~
FF | 00 | 00 | 00 00 00 00 | 83
~~~

## File Footer (offset 0x2E, 11 bytes)

~~~
BD 8A 9E 74 2A A2 9A B6 | 0A | 39 | 00
~~~

- Archive Digest = 0xB69AA22A749E8ABD, the fold of the checksum of block
  0 ([Archive Digest](#archive-digest)).
- Source Size = 0x0A = 10, on 1 byte.
- Compressed Frame Size = 0x39 = 57, the whole archive, on 1 byte.
- Size Lengths = 0x00: both sizes on 1 byte.

## Structural View

~~~
0x00..0x0F  File Header                (16 B)
0x10..0x17  RAW Block Header           ( 8 B)
0x18..0x21  RAW Payload                (10 B)
0x22..0x25  RAW Block Checksum         ( 4 B)
0x26..0x2D  EOF Block Header           ( 8 B)
0x2E..0x35  Archive Digest             ( 8 B)
0x36        Source Size                ( 1 B)
0x37        Compressed Frame Size      ( 1 B)
0x38        Size Lengths               ( 1 B)
~~~

## Seekable Variant

The same input compressed with the seek table enabled (zxc -z -C -1
-S sample.txt) yields a 77-byte archive:

~~~
00000000: F5 2E B0 9C 09 13 A0 00 00 00 00 00 00 00 0D 45
00000010: 00 00 00 0A 00 00 00 A0 48 65 6C 6C 6F 20 5A 58
00000020: 43 0A 90 BB A1 75 FF 00 00 00 00 00 00 83 FE 00
00000030: 00 0C 00 00 00 6F 10 00 00 00 00 00 00 00 16 00
00000040: 00 00 BD 8A 9E 74 2A A2 9A B6 0A 4D 00
~~~

The File Header differs in two fields: the Flags byte A0 sets both
HAS_CHECKSUM and HAS_SEEK_TABLE (0x80 | 0x20), and the Header Checksum
becomes 0D 45 (LE value 0x450D). The data and EOF blocks are unchanged.

A 20-byte SEK block is inserted between the EOF block and the File
Footer. Its header is FE 00 00 0C 00 00 00 6F: Compressed Payload
Size = 12, for one group made of an 8-byte Anchor and one 4-byte size
(below 4 GiB the fold is the size itself), and Header Checksum = 0x6F.
The group follows at offset 0x36:

~~~
10 00 00 00 00 00 00 00 | 16 00 00 00
~~~

The Anchor 0x10 = 16 is the offset of data block 0, right after the File
Header. The size 0x16 = 22 is the total on-disk size of that block: 8
(header) + 10 (payload) + 4 (checksum). Anchor plus size is 0x26, the
offset of the EOF block, as the group's sum must be.

The File Footer still ends the frame, so a decoder that parses it from
the end, starting with Size Lengths, works unchanged with seekable archives; only
Compressed Frame Size grows by the 20 bytes of the SEK block: BD 8A 9E
74 2A A2 9A B6 | 0A | 4D | 00 (Compressed Frame Size 0x4D = 77). A
sequential decoder learns from HAS_SEEK_TABLE that a SEK block precedes
the footer.

## Dictionary File

This subsection illustrates a minimal dictionary file
([Dictionary File Format](#dictionary-file-format)) whose content is the five ASCII bytes "hello". The
total file size is 149 bytes: a 16-byte header, 5 bytes of content,
and the mandatory 128-byte shared literal Huffman table.

~~~
00000000: C7 D1 B0 9C 02 00 05 00 34 07 FC 0C 00 00 C6 51
00000010: 68 65 6C 6C 6F 00 00 00 00 00 00 00 00 00 00 00
00000020: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00000030: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00000040: 00 00 00 00 00 00 00 20 00 02 00 02 20 00 00 00
00000050: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00000060: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00000070: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00000080: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00000090: 00 00 00 00 00
~~~

Dictionary header (offset 0x00, 16 bytes):

~~~
C7 D1 B0 9C | 02 | 00 | 05 00 | 34 07 FC 0C | 00 00 | C6 51
~~~

- C7 D1 B0 9C decodes to Magic = 0x9CB0D1C7.
- 02 means Dictionary Format Version 2.
- 00 means Flags = 0 (checksum algorithm id 0, no reserved bits set).
- 05 00 is Content Size = 5.
- 34 07 FC 0C is the Dictionary ID = 0x0CFC0734. It binds the
  (content, table) pair and matches the Dictionary ID stored in the
  File Header of any archive compressed with this dictionary.
- 00 00 are the two RESERVED bytes.
- C6 51 is the Header Checksum (LE value 0x51C6), computed over the
  16-byte header with bytes 0x0E..0x0F treated as zero.

Dictionary content (offset 0x10, 5 bytes):

~~~
68 65 6C 6C 6F   (ASCII "hello")
~~~

These raw bytes prefill the LZ77 window; they are not compressed.

Shared literal Huffman table (offset 0x15, 128 bytes):

~~~
... 20 00 02 00 02 20 ...   (all other bytes 0x00)
~~~

256 4-bit code lengths packed two-per-byte (low nibble first;
[Shared-Table Huffman Literal Section](#shared-table-huffman-literal-section)). Symbols absent from the training
distribution carry length 0; here only the bytes of "hello" have
codes (for example the nibble at table index 'e' = 0x65 gives length
2), so every other entry is zero.

# Acknowledgements
<!--rfc {:numbered="false"} -->

The author thanks the contributors to the LZ77 and Huffman coding
literature whose work this format builds upon, and the maintainers
of the kramdown-rfc and xml2rfc toolchains used to produce this
document.

# Reference Implementation
<!--rfc {:numbered="false"} -->

The reference implementation of an encoder and decoder for the format
defined by this document is version 1.0.0 of the ZXC library
[\[ZXC-IMPL\]](https://github.com/hellobertrand/zxc/releases/tag/v1.0.0), which freezes Format Version 9. Its source tree carries
conformance vectors, valid and invalid, and golden archives against
which an independent implementation can be checked. See [\[ZXC-WP\]](https://github.com/hellobertrand/zxc/blob/v1.0.0/docs/WHITEPAPER.md) for
design notes.
