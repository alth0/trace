"""Convert GitHub display-math delimiters for Doxygen's Markdown parser."""

import sys
from pathlib import Path


def main():
    source = Path(sys.argv[1]).read_text(encoding="utf-8")
    in_math = False
    output = []
    for line in source.splitlines(keepends=True):
        if line.strip() == "$$":
            delimiter = r"\f]" if in_math else r"\f["
            output.append(delimiter + ("\n" if line.endswith("\n") else ""))
            in_math = not in_math
        else:
            output.append(line)

    if in_math:
        raise ValueError(f"Unclosed display math block in {sys.argv[1]}")
    sys.stdout.buffer.write("".join(output).encode("utf-8"))


if __name__ == "__main__":
    main()
