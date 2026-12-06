# SPDX-License-Identifier: GPL-2.0-or-later
"""Extract factual coverage identifiers from pinned Intel SDM volumes."""

from collections import Counter
from dataclasses import dataclass
import hashlib
import re
import subprocess
from pathlib import Path

MANUALS = {
    1: ("245317-006", "8a6b8dafa6c2d1b52cdee89c7f89dd8f2d42b67f9c31bbbaac897f56f6e5492d"),
    2: ("245318-006", "f08296c0c7ded2e4c9fd47555e43cc7499b07f40fcecf007cc1a3aef5949b029"),
    3: ("323207-001", "67cdd91b3d3781fc432fc1c2c1b31053d1f611ddc5064209431fc32029ffe6f2"),
    4: ("323208-001", "b1c6a84ceb532670de204a8f3e325f31f86ccf351935fd50b5a4d46be959ec45"),
}
NATIVE_UPDATE = "248699-014"
NATIVE_UPDATE_SHA256 = "ec5a43b69426561b9d451b3b4aee59e58bd9033143e6a1af0a445cfd46a40387"
REPLACEMENT_FAMILIES = {
    "A": "br", "B": "brl", "C": "mov-dahr", "D": "hint", "E": "itc",
    "F": "itr", "G": "ld", "H": "lfetch", "I": "mov-indirect", "J": "st",
}

NATIVE_PAGE = re.compile(
    r"Volume 3: Instruction Reference +3:(\d+)|3:(\d+) +Volume 3: Instruction Reference"
)
NATIVE_FORM = re.compile(
    r"(?m)^ *\(?qp\)? +([a-z][a-z0-9.]*).*? +([AIBMFX]\d+|pseudo-op)\b"
    r"|^ *([a-z][a-z0-9.]*) +.*? +([AIBMFX]\d+|pseudo-op)\b",
    re.MULTILINE,
)
IA32_HEADING = re.compile(
    r"^([A-Z][A-Z0-9_.]*(?:cc|n)?"
    r"(?:[/, ]+[A-Z][A-Z0-9_.]*(?:cc|n)?)*)\s*(?:-?[—–]|: )\s*.+$"
)
PAL_ENTRY = re.compile(
    r"(?m)^(?:\f?Table (11-\d+)\.|(PAL_[A-Z0-9_]+)[a-z]? +(\d+) +(?:Req|Opt)\.)"
)
CONTENTS_NUMBER = re.compile(r"^ *([1-9]\d?(?:\.[1-9]\d*)*) +([^ .].*?) *$")
BODY_NUMBER = re.compile(r"(?m)^ *([1-9]\d?(?:\.[1-9]\d*)+) +(\S[^\n]*?) *$")
CHAPTER_HEADING = re.compile(r"(.+?) {4,}([1-9]\d?) *$")
PART_NUMBER = {"I": 1, "II": 2}
CONTENTS_LEADERS = re.compile(r" *(?:\. *){2,}$")


@dataclass(frozen=True)
class Heading:
    volume: int
    part: int
    number: str
    page: int
    title: str
    in_contents: bool

    @property
    def category(self):
        if self.number.split(".", 1)[0] == "1":
            return "introduction"
        if self.part == 2 and self.volume == 1:
            return "optimization-guide"
        if self.part == 2 and self.volume == 2:
            return "system-programmer-guide"
        return "architecture"


def extract_native(manual):
    for page in manual.split("\f"):
        found = NATIVE_PAGE.search(page)
        body = re.search(r"(?ms)^( *)Format:(.*?)^ *(?:Description|Operation):", page)
        if not (found and body):
            continue
        number = next(int(group) for group in found.groups() if group)
        name = page.strip().splitlines()[0].strip()
        family = "-".join(re.findall(r"[a-z0-9.]+", name))
        # Chapter 2 sometimes continues a format block on the next page.
        # The chapter 4 section rows also require comprehensive format coverage.
        yield f"sdm-native:{family}", f"v3 p.3:{number}"
        # Preserve the column of the first mnemonic for wrapped rows.
        block = " " * (len(body[1]) + len("Format:")) + body[2]
        for index, (mnemonic, form) in enumerate(native_format_rows(block, number), start=1):
            yield f"sdm-form:{family}:{mnemonic}:{form}:{index}", f"v3 p.3:{number}"


def native_format_rows(block, page):
    pending = ""
    indent = 0
    for line in block.splitlines():
        text = line.strip()
        if not text:
            continue
        column = len(line) - len(line.lstrip())
        if pending:
            if column <= indent or NATIVE_FORM.match(text):
                raise ValueError(f"incomplete native Format row on page 3:{page}: {pending}")
            text = f"{pending} {text}"
        else:
            indent = column
        match = NATIVE_FORM.match(text)
        if match:
            yield match[1] or match[3], match[2] or match[4]
            pending = ""
        else:
            pending = text
    if pending:
        raise ValueError(f"incomplete native Format row on page 3:{page}: {pending}")


def extract_ia32(manual):
    references = {}
    for page in manual.split("\f"):
        if not page.strip():
            continue
        page_number = re.search(r"(?m)^ *4:(\d+) +Volume 4:|Volume 4:.*? +4:(\d+) *$", page)
        heading = IA32_HEADING.fullmatch(page.strip().splitlines()[0])
        if not (heading and page_number):
            continue
        number = next(group for group in page_number.groups() if group)
        for mnemonic in re.split(r"[/, ]+", heading[1].strip()):
            references.setdefault(mnemonic, []).append(f"4:{number}")
    for mnemonic, pages in references.items():
        yield f"sdm-ia32:{mnemonic}", f"v4 {', '.join(pages)}"


def check_instruction_index(rows, manual):
    index = re.split(r"\f\s*Index\s*\n", manual, maxsplit=1)[1]
    pages = {int(number) for number in re.findall(r"\b3:(\d+)\b", index)
             if 14 <= int(number) <= 280}
    found = {int(reference.split(":")[-1]) for key, reference in rows.items()
             if key.startswith("sdm-native:")}
    # The alphabetical index puts these ten reference pages under mov.
    grouped_mov_pages = {174, 175, 177, 178, 179, 180, 183, 184, 185, 186}
    if found != pages | grouped_mov_pages:
        raise ValueError("native instruction pages disagree with the SDM index")
    # The combined alphabetical index is printed in Volume 3.
    ia32_pages = {int(number) for key, reference in rows.items()
                  if key.startswith("sdm-ia32:")
                  for number in re.findall(r"\b4:(\d+)\b", reference)}
    mnemonics = re.findall(
        r"\b[A-Z][A-Za-z0-9.]+ Instruction ((?:[1-4]:\d+(?:, )?)+)", index
    )
    indexed_pages = {int(number) for references in mnemonics
                     for number in re.findall(r"\b4:(\d+)\b", references)}
    missing = indexed_pages - ia32_pages
    if missing:
        raise ValueError(f"missing IA-32 instruction index pages: {sorted(missing)}")


def contents_headings(volume, manual):
    # splitlines treats a form feed as a line boundary even when the
    # contents entry starts immediately after the page break.
    lines = manual.splitlines()
    try:
        start = next(i for i, line in enumerate(lines) if line.strip() == "Contents") + 1
    except StopIteration as error:
        raise ValueError(f"missing Volume {volume} contents") from error

    part = 1
    pending = None
    page_number = re.compile(rf"(?<!\d){volume}:(\d+) *$")
    for line in lines[start:]:
        stripped = line.strip()
        if stripped in ("Figures", "Tables"):
            break
        if match := re.match(r"Part (I|II):", stripped):
            if pending:
                raise ValueError(f"unfinished Volume {volume} contents entry {pending[1]}")
            part = PART_NUMBER[match[1]]
            continue
        if match := CONTENTS_NUMBER.match(line):
            if pending:
                raise ValueError(f"unfinished Volume {volume} contents entry {pending[1]}")
            pending = (part, match[1], match[2])
        elif pending and stripped:
            pending = (*pending[:2], pending[2] + " " + stripped)
        else:
            continue
        if number := page_number.search(pending[2]):
            title = CONTENTS_LEADERS.sub("", pending[2][:number.start()]).rstrip()
            yield Heading(volume, pending[0], pending[1], int(number[1]), title, True)
            pending = None
    if pending:
        raise ValueError(f"unfinished Volume {volume} contents entry {pending[1]}")


def numbered_body_pages(volume, manual):
    pages = manual.split("\f")
    number = re.compile(rf"\b{volume}:(\d+)\b")
    offsets = Counter()
    for physical, page in enumerate(pages):
        lines = page.rstrip().splitlines()
        # Running footers have the printed page number next to the
        # volume title. Contents page leaders and cross-references do not.
        for line in lines[-3:]:
            if "Volume " in line or "Intel" in line:
                if match := number.search(line):
                    offsets[physical - int(match[1])] += 1
    if not offsets:
        raise ValueError(f"missing Volume {volume} body pagination")
    offset, _ = offsets.most_common(1)[0]
    for physical, page in enumerate(pages[offset + 1:], start=offset + 1):
        if page.lstrip().startswith("Index\n"):
            break
        yield physical - offset, page


def section_headings(volume, manual):
    """Return numbered section headings checked against the printed body."""
    contents = {}
    for item in contents_headings(volume, manual):
        key = (item.part, item.number)
        if key in contents:
            raise ValueError(f"duplicate Volume {volume} contents entry {item.number}")
        contents[key] = item
    if not contents:
        raise ValueError(f"empty Volume {volume} section contents")

    pages = list(numbered_body_pages(volume, manual))
    footer = re.compile(rf"^ *Volume {volume}(?:, Part (\d+))?: *(.*?) +{volume}:(\d+) *$")
    body = {}
    for page_number, page in pages:
        lines = [line.strip() for line in page.splitlines() if line.strip()]
        footers = [match for line in lines[-3:] if (match := footer.fullmatch(line))]
        if not footers:
            continue
        printed = footers[-1]
        part = int(printed[1]) if printed[1] else 1
        title_lines = []
        for line in lines[:3]:
            if match := CHAPTER_HEADING.fullmatch(line):
                title = " ".join((*title_lines, match[1]))
                if title.split() == printed[2].split():
                    key = (part, match[2])
                    if key in body:
                        raise ValueError(f"duplicate Volume {volume} Part {part} chapter {match[2]}")
                    body[key] = Heading(volume, part, match[2], page_number, title, False)
                    break
            title_lines.append(line)

    part_two = min((item.page for item in body.values() if item.part == 2), default=float("inf"))
    for page_number, page in pages:
        part = 2 if page_number >= part_two else 1
        for match in BODY_NUMBER.finditer(page):
            key = (part, match[1])
            if key in body:
                raise ValueError(f"duplicate Volume {volume} Part {part} body heading {match[1]}")
            body[key] = Heading(volume, part, match[1], page_number, match[2].strip(), False)

    for key, item in contents.items():
        located = body[key].page if key in body else None
        if located != item.page:
            location = "missing" if located is None else str(located)
            raise ValueError(f"Volume {volume} Part {item.part} heading {item.number} "
                             f"listed on {item.page} but found on {location}")
        yield item

    # The contents omits many levels below a listed section. Accept a
    # body heading only if all numbered ancestors lead to a chapter.
    for key, item in body.items():
        if key in contents:
            continue
        elements = item.number.split(".")
        ancestors = [(item.part, ".".join(elements[:n])) for n in range(1, len(elements))]
        if all(ancestor in body for ancestor in ancestors):
            yield item


def extract_sections(volume, manual):
    for item in section_headings(volume, manual):
        if item.category in ("introduction", "optimization-guide"):
            continue
        part = "-p2" if item.part == 2 else ""
        label = f"v{volume} Part II" if item.part == 2 else f"v{volume}"
        yield f"sdm-section:v{volume}{part}:{item.number}", f"{label} p.{volume}:{item.page}"


def extract_catalog(manuals):
    rows = dict(extract_native(manuals[3]))
    rows.update(extract_ia32(manuals[4]))
    check_instruction_index(rows, manuals[3])
    for volume, manual in manuals.items():
        rows.update(extract_sections(volume, manual))
    pal_table = manuals[2].split("\n11.10.1 PAL Procedure Summary\n", 1)[1]
    pal_table = pal_table.split("\n11.10.2", 1)[0]
    for match in PAL_ENTRY.finditer(pal_table):
        if match[1]:
            table = match[1]
        else:
            rows[f"sdm-pal:{match[2]}"] = f"v2 Table {table}, index {match[3]}"
    for kind in ("sdm-native", "sdm-form", "sdm-ia32", "sdm-section", "sdm-pal"):
        if not any(key.startswith(f"{kind}:") for key in rows):
            raise ValueError(f"empty SDM inventory category {kind}")
    return rows


def replacement_formats(page, letter):
    footer = re.search(
        r"(?m)^(?: *(\d+) +Intel.*Specification Update *|Intel.*Specification Update +(\d+) *)$",
        page,
    )
    body = re.search(r"(?ms)^( *)Format:(.*?)^ *(?:Description|Operation):", page)
    if not (footer and body):
        raise ValueError(f"missing native Format block or page number in V3-{letter}")
    number = next(int(value) for value in footer.groups() if value)
    block = " " * (len(body[1]) + len("Format:")) + body[2]
    # The brl replacement repeats a bare Format: label after its last row.
    if letter == "B":
        block = re.sub(r"(?m)^ *Format: *\n(?=\s*$)", "", block)
    rows = list(native_format_rows(block, number))
    if not rows:
        raise ValueError(f"empty native Format block in V3-{letter}")
    return number, rows


UPDATE_FOOTER = re.compile(
    r"(?m)^(?: *(\d+) +Intel.*Specification Update *|Intel.*Specification Update +(\d+) *)$"
)
UPDATE_HEADING = re.compile(r"^ *(V[1-4]-[A-Z]{1,2})\b")
UPDATE_SEPARATOR = " | "
# Each row identifies the corresponding item of the base edition. Tables and
# figures without their own ledger entry are attached to their enclosing section.
UPDATE_SECTIONS = {
    "V1-A": ("v1:3.1.8.11",),
    "V1-B": ("v1:4.4.6.1", "v1:4.4.6.2", "v1:4.4.6.3"),
    "V1-C": ("v1:4.7",),
    "V2-A": ("v2:4.1.1.2",),
    "V2-B": ("v2-p2:5.2.1.1", "v2-p2:5.2.2.1"),
    "V2-C": ("v2:4.1.1.4",),
    "V2-D": ("v2:4.1.1.5",),
    "V2-E": ("v2:5.8.3.9",),
    "V2-F": ("v2:7.2",),
    "V2-G": ("v2:7.2.1", "v2:7.2.3"),
    "V2-H": ("v2:11.5.2", "v2:11.4.2.1"),
    "V2-I": ("v2:11.6.1.3",),
    "V2-J": ("v2:11.6.1.5",),
    "V2-K": ("v2:11.3.2.1", "v2:11.4.2.1", "v2:11.7.1"),
    "V2-L": ("v2:11.7.4.1.3", "v2:11.7.4.3.5"),
    "V2-M": ("v2:11.10", "v2:11.10.2.1.1", "v2:11.10.2.2.6", "v2:11.10.2.3",
             "v2:11.10.2.4", "v2:11.10.2.5"),
    "V2-U": ("v2:11.10.1",),  # Table 11-50
    "V2-DD": ("v2-p2:13.3.4",),
    "V2-EE": ("v2-p2:13.3.3",),
    "V4-A": ("v4:2.3",),
}
UPDATE_PAL = {
    "V2-N": ("BRAND_INFO",),
    "V2-O": ("HALT_INFO",),
    "V2-P": ("MC_DYNAMIC_STATE",),
    "V2-Q": ("MC_ERROR_INFO", "MC_ERROR_INJECT"),
    "V2-R": ("PERF_MON_INFO",),
    "V2-S": ("VP_INFO",),
    "V2-T": ("VP_REGISTER",),
    "V2-U": ("PLATFORM_ADDR",),
    "V2-V": ("PSTATE_INFO",),
    "V2-W": ("GET_HW_POLICY", "SET_HW_POLICY"),
    "V2-X": ("TEST_PROC",),
    "V2-Y": ("VM_TR_READ",),
    "V2-Z": ("VP_INIT_ENV",),
    "V2-AA": ("VP_RESTORE",),
    "V2-BB": ("VP_SAVE", "VP_TERMINATE"),
    "V2-CC": ("PROC_GET_FEATURES", "PROC_SET_FEATURES"),
}


@dataclass(frozen=True)
class UpdatePage:
    printed: int
    pdf: int
    text: str


def replacement_pages(manual):
    """Locate replacement spans at their printed headings and page footers."""
    spans = {}
    appendix = None
    for pdf_number, page in enumerate(manual.split("\f"), start=1):
        heading = UPDATE_HEADING.match(page)
        footer = UPDATE_FOOTER.search(page)
        if not footer:
            continue
        number = int(footer[1] or footer[2])
        if heading:
            appendix = heading[1]
            if appendix in spans:
                raise ValueError(f"duplicate printed replacement heading: {appendix}")
            spans[appendix] = []
        if appendix:
            if page.strip() == footer[0].strip():
                continue  # Blank reverse page between appendices.
            spans[appendix].append(UpdatePage(number, pdf_number, page))
    expected = (set(UPDATE_SECTIONS) | set(UPDATE_PAL) | {"V3-K", "V3-L", "V3-M"}
                | {f"V3-{letter}" for letter in REPLACEMENT_FAMILIES})
    if spans.keys() != expected:
        raise ValueError(f"unexpected replacement headings: {sorted(spans.keys() ^ expected)}")
    return spans


def merge_replacement_references(rows, spans, native, format_titles):
    result = rows.copy()

    def attach(key, appendix, page=None, *, new=False):
        if key not in result and not new:
            raise ValueError(f"unmapped replacement {appendix}: {key}")
        pages = spans[appendix]
        if page is None:
            first, last = pages[0], pages[-1]
        else:
            first = last = next(item for item in pages if item.printed == page)
        reference = f"p.{first.printed}" if first == last else f"pp.{first.printed}–{last.printed}"
        if first.printed != first.pdf or last.printed != last.pdf:
            reference += f" [PDF p.{first.pdf}]" if first == last else f" [PDF pp.{first.pdf}–{last.pdf}]"
        reference = f"{NATIVE_UPDATE} {appendix} {reference}"
        result[key] = result[key] + UPDATE_SEPARATOR + reference if key in result else reference

    for appendix, sections in UPDATE_SECTIONS.items():
        for section in sections:
            key = "sdm-section:" + section
            number = section.partition(":")[2]
            page = next((p.printed for p in spans[appendix]
                         if re.search(rf"(?m)^ *{re.escape(number)} +\S", p.text)), None)
            if key not in result and page is None:
                raise ValueError(f"replacement {appendix} lacks a printed heading for {key}")
            attach(key, appendix, page, new=True)
    for appendix, procedures in UPDATE_PAL.items():
        for procedure in procedures:
            attach("sdm-pal:PAL_" + procedure, appendix)
    attach("sdm-ia32:CPUID", "V4-A")

    for letter, (page, entries) in native.items():
        appendix = f"V3-{letter}"
        family = REPLACEMENT_FAMILIES[letter]
        key = f"sdm-native:{family}"
        if not update_reference(result[key]):
            attach(key, appendix)
        for index, (mnemonic, form) in enumerate(entries, start=1):
            key = f"sdm-form:{family}:{mnemonic}:{form}:{index}"
            if not update_reference(result[key]):
                attach(key, appendix, page)

    for chapter, appendix in enumerate(("V3-K", "V3-L", "V3-M"), 3):
        prefix = f"sdm-section:v3:{chapter}"
        headings = {}
        title_pages = {}

        def normalize_title(title):
            return re.sub(r"[^a-z0-9]+", " ", title.casefold()).strip()

        for page in spans[appendix]:
            for number, title in BODY_NUMBER.findall(page.text):
                if number.startswith(f"{chapter}."):
                    headings.setdefault("sdm-section:v3:" + number, page.printed)
                    title_pages.setdefault(normalize_title(title), set()).add(page.printed)
        # Chapter 4 reorganizes its numbering. Preserve original citations,
        # link the whole replacement, and enumerate additional numbered headings.
        for key in list(result):
            if key == prefix or key.startswith(prefix + "."):
                number = key.rsplit(":", 1)[1]
                page = headings.get(key)
                if chapter == 4 and key != prefix:
                    # Sections can move. Cite the matching title when it is
                    # unambiguous, falling back to the complete replacement.
                    title = format_titles[number]
                    matches = title_pages.get(normalize_title(title), set())
                    page = next(iter(matches)) if len(matches) == 1 else None
                attach(key, appendix, page)
        for key, page in headings.items():
            if key not in result:
                attach(key, appendix, page, new=True)
    return result


def extract_native_update(manual):
    replacements = {}
    for page in manual.split("\f"):
        header = re.match(r"V3-([A-J])\b", page)
        if header:
            letter = header[1]
            if letter in replacements:
                raise ValueError(f"duplicate native replacement page V3-{letter}")
            replacements[letter] = replacement_formats(page, letter)
    missing = set(REPLACEMENT_FAMILIES) - replacements.keys()
    if missing:
        raise ValueError("missing native replacements: " + ", ".join(f"V3-{x}" for x in sorted(missing)))
    return replacements


def merge_native_update(base, replacements):
    result = base.copy()
    for letter, (page, rows) in replacements.items():
        family = REPLACEMENT_FAMILIES[letter]
        reference = f"{NATIVE_UPDATE} p.{page}"
        result.setdefault(f"sdm-native:{family}", reference)
        for index, (mnemonic, form) in enumerate(rows, start=1):
            result.setdefault(f"sdm-form:{family}:{mnemonic}:{form}:{index}", reference)
    return result


def update_reference(reference):
    return reference.startswith(f"{NATIVE_UPDATE} ")


def from_pdfs(directories):
    """Return the inventory and whether the pinned update was supplied."""
    expected = {digest: volume for volume, (_, digest) in MANUALS.items()}
    paths = {}
    update = None
    for directory in directories:
        if not directory.is_dir():
            raise ValueError(f"manual directory does not exist: {directory}")
        for path in sorted(directory.glob("*.pdf")):
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            if digest in expected:
                paths[expected[digest]] = path
            elif digest == NATIVE_UPDATE_SHA256:
                update = path
    missing = sorted(set(MANUALS) - set(paths))
    if missing:
        documents = ", ".join(MANUALS[volume][0] for volume in missing)
        raise ValueError(f"pinned SDM PDFs missing: {documents}")

    def layout(path):
        return subprocess.check_output(["pdftotext", "-layout", str(path), "-"], encoding="utf-8")

    manuals = {volume: layout(path) for volume, path in paths.items()}
    base = extract_catalog(manuals)
    if update:
        text = layout(update)
        native = extract_native_update(text)
        spans = replacement_pages(text)
        titles = {heading.number: heading.title for heading in section_headings(3, manuals[3])}
        return merge_replacement_references(merge_native_update(base, native), spans, native, titles), True
    return base, False


# These base rows are replaced by the corrected formats in V3-G, V3-H,
# and V3-J. Other rows, including the historical M48 hint, remain applicable.
REPLACED_BASE_ROWS = {
    "ld": {1, 4, 5, 6},
    "lfetch": {1, 2, 3, 4, 5, 6},
    "st": {1, 3, 4},
}


def effective_native_catalog(rows):
    updated = {key.split(":")[1] for key, reference in rows.items()
               if key.startswith("sdm-form:") and update_reference(reference)}

    def superseded(key, reference):
        if not key.startswith("sdm-form:") or update_reference(reference):
            return False
        _, family, _, _, index = key.split(":")
        return family in updated and int(index) in REPLACED_BASE_ROWS.get(family, ())

    return {key: ref for key, ref in rows.items() if not superseded(key, ref)}


def read_catalog(path: Path, *, include_update=True, effective=True):
    rows = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        key, reference = line.split("\t")
        if not include_update:
            if update_reference(reference):
                continue
            reference = reference.partition(UPDATE_SEPARATOR)[0]
        if key in rows:
            raise ValueError(f"duplicate SDM entry {key}")
        rows[key] = reference
    if not rows:
        raise ValueError("empty SDM inventory")
    return effective_native_catalog(rows) if effective else rows
