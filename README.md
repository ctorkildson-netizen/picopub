# PicoPub

An ebook reader for the ClockworkPi PicoCalc. It reads EPUB books straight from the SD card, as well as plain text (`.txt`) and HTML (`.htm`, `.html`) files. It doesn't convert them on a PC first.

Needs an RP2350 board (Pico 2, Pico 2 W, Pico Plus 2 W) with [Blair Leduc's shell](https://github.com/BlairLeduc/picocalc-shell) on the card.

## Installing

Copy `picopub.uf2` to `/pico2-apps/` on the card, and put your books in `/books`. Run from the shell:

    picopub

PicoPub opens the last book you read, at the page you were on. Esc goes to the list of books, and Esc there goes back to the shell. To open a particular book:

    picopub /books/neuromancer.epub

To start reading as soon as the PicoCalc is switched on, put `picopub` as the last line of `/etc/profile`.

Two books to start with, from Project Gutenberg, come with each release as `sample-books.zip`: Edgar Rice Burroughs's *A Princess of Mars* (EPUB) and Mark Twain's *A Connecticut Yankee in King Arthur's Court* (plain text). Unzip it onto the card and they land in `/books`.

## Naming your books

The list shows the first 24 characters of each file's name, and sorts by name, so a consistent pattern helps: **Author - Title** (`Gibson, William - Neuromancer.epub`), with a series number if you like (`Wells, Martha - Murderbot 1 - All Systems Red.epub`). The panel on the right shows the whole title, when you last read the book, and the page you reached.

## Keys

| Key | What it does |
|---|---|
| Space, Right, Down, PgDn, Enter | next page |
| Left, Up, PgUp, Backspace | previous page |
| Home, End | first page, last page |
| < and > | 10 pages back, 10 pages forward |
| C | contents: Up and Down to choose, Enter to go there, Esc to come back |
| G | go to a page by number |
| / | find words: type them and press Enter. The page with the next place they appear opens, with the words highlighted. Press / and Enter again for the place after that. Capitals and accents don't matter |
| I | dark text on light, or light text on dark |
| + and − | larger and smaller text |
| ? or F1 | the keys, on screen |
| Shift+F5 | screenshot to `/screenshots` |
| Esc | back to the list of books |

Your place is saved two seconds after each page turn, so you can just switch the PicoCalc off. If you forget, PicoPub switches it off after ten minutes without a key press. (This needs keyboard firmware that supports switching off, BIOS 1.4 or later. Without it, PicoPub stays on.)

## What it does with a book

The first time a book is opened, PicoPub prepares it: it keeps the text in a simpler file of its own and counts the pages. That's done once (a few seconds for a novel, half a minute for a 4 MB omnibus) and kept in `/books/.picopub/`. Delete that folder at any time; it's remade when needed.

- **Contents** come from the book's own table of contents. If it has none, or only one entry, PicoPub makes one from the book's headings and from paragraphs like "Chapter 3" or "Part One".
- **Text** keeps paragraphs, headings, italic and bold, line breaks and scene breaks. Pictures show as *[illustration]*. Tables become plain paragraphs.
- **Characters:** the fonts have the Latin alphabet with its accents (Latin-1), curly quotes and dashes. Other Latin letters are shown without their accents, and ligatures are spelled out. Books in other alphabets are refused with a message.
- **Plain text files** may be one paragraph per line, or have lines broken at about 70 characters with blank lines between paragraphs (Project Gutenberg's style). PicoPub works out which, and joins words broken across lines. In scanned books it leaves out page numbers and running heads. UTF-8, UTF-16 and Windows-1252 (ISO-8859-1) are all read.
- **Not supported:** books locked with DRM (PicoPub says so), pictures, PDF.

## Building

    git clone --recursive https://github.com/ctorkildson-netizen/picopub
    cd picopub
    cmake -S . -B build -G Ninja -DPICO_SDK_PATH=/path/to/pico-sdk
    ninja -C build

`./build-host.sh` builds two programs for a PC that use the same code. `ppdump` prepares a book and prints what was kept. `pphost` runs the reader with keys given on the command line and saves screenshots. Both treat `./card` (or `$PP_CARD`) as the SD card.

## Thanks and licences

PicoPub is MIT licensed. It uses [miniz](https://github.com/richgel999/miniz) (MIT) for EPUB's zip files, the DejaVu fonts (see `fonts/LICENSE-DejaVu.txt`), Blair Leduc's [picocalc-text-starter](https://github.com/BlairLeduc/picocalc-text-starter) drivers (MIT), and the file list from [picocalc-extras](https://github.com/ctorkildson-netizen/picocalc-extras). It's the second ebook reader for the PicoCalc: astennumero's [PicoCalc eBook Reader](https://github.com/astennumero) came first. That one converts books to its own format on a PC.
