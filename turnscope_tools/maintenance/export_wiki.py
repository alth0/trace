"""Export the repository's Markdown guides for the separate GitHub Wiki."""

import argparse
from pathlib import Path
import re
from urllib.parse import quote, unquote, urlsplit


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "wiki"
REPOSITORY = "https://github.com/alth0/mt07-esp32s3-telmod"
LINK = re.compile(r"(\]\()([^\s)]+)(\))")


def export_page(page, pages):
    def replace_link(match):
        prefix, link, suffix = match.groups()
        parts = urlsplit(link)
        if parts.scheme or parts.netloc or not parts.path:
            return match.group()
        target = (page.parent / unquote(parts.path)).resolve()
        if target in pages:
            url = f"{REPOSITORY}/wiki/{quote(target.stem)}"
        elif target.is_relative_to(ROOT) and target.exists():
            path = quote(target.relative_to(ROOT).as_posix())
            view = "tree" if target.is_dir() else "blob"
            url = f"{REPOSITORY}/{view}/main/{path}"
        else:
            raise ValueError(f"{page.name} refers to missing or external path {link}")
        if parts.fragment:
            url += f"#{parts.fragment}"
        return f"{prefix}{url}{suffix}"

    return LINK.sub(replace_link, page.read_text(encoding="utf-8"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path, help="Local Wiki clone or an export folder")
    destination = parser.parse_args().destination.resolve()
    if destination.is_relative_to(SOURCE):
        parser.error("choose a destination outside the source wiki directory")
    pages = sorted(SOURCE.glob("*.md"))
    if not pages:
        parser.error(f"wiki pages are missing from {SOURCE}")
    try:
        exported = {page.name: export_page(page, pages) for page in pages}
        destination.mkdir(parents=True, exist_ok=True)
        for name, content in exported.items():
            (destination / name).write_text(content, encoding="utf-8")
    except (OSError, ValueError) as error:
        parser.exit(1, f"Wiki export failed: {error}\n")
    print(f"Exported {len(exported)} pages to {destination}")


if __name__ == "__main__":
    main()
