"""mkfold.py -- make src/foldtab.c: what PicoPub shows for a character its
fonts don't have.

    python3 mkfold.py > ../src/foldtab.c

The fonts have ASCII, Latin-1 and eight typographic characters.  Anything
else from the Latin alphabets is folded to the nearest of those (a letter
without its accent, a ligature spelt out), and a few symbols get stand-ins.
A character that isn't here shows as '?' (and is counted, so a book in
another script can be recognised)."""
import unicodedata, sys

# the typographic characters the fonts have, and the byte each is kept as
# (their places in Windows-1252)
KEEP = {0x2018: 0x91, 0x2019: 0x92, 0x201C: 0x93, 0x201D: 0x94,
        0x2013: 0x96, 0x2014: 0x97, 0x2026: 0x85, 0x2022: 0x95}

HAND = {
    0x0152: 'OE', 0x0153: 'oe', 0x0131: 'i', 0x0141: 'L', 0x0142: 'l',
    0x0110: 'D', 0x0111: 'd', 0x0126: 'H', 0x0127: 'h', 0x0166: 'T', 0x0167: 't',
    0x0132: 'IJ', 0x0133: 'ij', 0x013F: 'L', 0x0140: 'l', 0x0149: "'n",
    0x014A: 'N', 0x014B: 'n', 0x017F: 's', 0x0192: 'f', 0x0180: 'b',
    0x01C4: 'DZ', 0x01C5: 'Dz', 0x01C6: 'dz', 0x01C7: 'LJ', 0x01C8: 'Lj', 0x01C9: 'lj',
    0x01CA: 'NJ', 0x01CB: 'Nj', 0x01CC: 'nj', 0x0218: 'S', 0x0219: 's', 0x021A: 'T', 0x021B: 't',
    0x02BC: '’', 0x02BB: '‘', 0x02C6: '^', 0x02DC: '~', 0x02B9: "'", 0x02BA: '"',
    0x2010: '-', 0x2011: '-', 0x2012: '–', 0x2015: '—', 0x2212: '-',
    0x201A: ',', 0x201B: '‘', 0x201E: '“', 0x201F: '“',
    0x2032: "'", 0x2033: '"', 0x2035: "'", 0x2039: '<', 0x203A: '>',
    0x2020: '+', 0x2021: '++', 0x2030: '%o', 0x2044: '/', 0x2043: '-', 0x2027: '·',
    0x20AC: 'EUR', 0x2122: '(TM)', 0x2116: 'No.', 0x2190: '<-', 0x2192: '->',
    0x2194: '<->', 0x21D2: '=>', 0x2264: '<=', 0x2265: '>=', 0x2260: '/=', 0x2248: '~',
    0x221E: 'oo', 0x2022: None, 0x25CF: '•', 0x25E6: '•', 0x2023: '•', 0x2043: '-',
    0x2219: '·', 0x22C5: '·', 0x2715: 'x', 0x2713: 'v', 0x2605: '*', 0x2606: '*',
    0x2042: '***', 0x2051: '**', 0x2E3A: '——', 0x2E3B: '———',
    0x00A0: None,
}
# spaces of all widths are spaces; the ones with no width are nothing
for cp in range(0x2000, 0x200B): HAND[cp] = ' '
for cp in (0x202F, 0x205F, 0x3000): HAND[cp] = ' '
for cp in (0x200B, 0x200C, 0x200D, 0x2060, 0xFEFF, 0x00AD, 0x200E, 0x200F): HAND[cp] = ''
for cp in range(0x0300, 0x0370): HAND[cp] = ''     # combining accents: the letter's already out

def shown(s):
    """s as bytes the fonts have, or None if it can't be"""
    out = bytearray()
    for ch in s:
        c = ord(ch)
        if 32 <= c < 127 or 160 <= c < 256: out.append(c)
        elif c in KEEP: out.append(KEEP[c])
        else: return None
    return bytes(out)

table = {}
ranges = [(0x0100, 0x0250), (0x0250, 0x0370), (0x1E00, 0x1F00), (0x2000, 0x2070),
          (0x2070, 0x20A0), (0x2100, 0x2190), (0x2190, 0x2300), (0x2460, 0x24FF),
          (0x2500, 0x2600), (0x2600, 0x2800), (0x2E00, 0x2E80), (0xFB00, 0xFB07),
          (0xFF01, 0xFF5F)]
for lo, hi in ranges:
    for cp in range(lo, hi):
        if cp in KEEP: continue
        if cp in HAND:
            if HAND[cp] is None: continue
            b = shown(HAND[cp])
        else:
            d = unicodedata.normalize('NFKD', chr(cp))
            d = ''.join(ch for ch in d if not unicodedata.combining(ch))
            b = shown(d) if d and d != chr(cp) else None
        if b is not None and len(b) <= 3:
            table[cp] = b
for cp, s in HAND.items():
    if s is not None and cp not in table and cp not in KEEP:
        b = shown(s)
        if b is not None and len(b) <= 3: table[cp] = b

out = sys.stdout
out.write('/* foldtab.c -- made by fonts/mkfold.py; do not edit. */\n#include <stdint.h>\n\n')
out.write('/* each: the character, then up to three bytes to show for it (0-padded) */\n')
out.write('const uint8_t fold_tab[][5] = {\n')
for cp in sorted(table):
    b = table[cp] + bytes(3 - len(table[cp]))
    out.write('\t{ 0x%02X, 0x%02X, %d, %d, %d },\n' % (cp >> 8, cp & 0xFF, b[0], b[1], b[2]))
out.write('};\nconst int fold_count = %d;\n' % len(table))
print('%d characters folded' % len(table), file=sys.stderr)
