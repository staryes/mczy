#!/usr/bin/env python3
"""Build context.txt, the word-context model used by ContextWalk.cpp.

usage: build.py data.txt counts.tsv.gz context.txt

data.txt is McBopomofo's dictionary. counts.tsv.gz holds word counts from a
corpus segmented with that dictionary: "word<TAB>count" lines, each followed by
"<TAB>next-word<TAB>count" lines for the words seen right after it. The word
"<s>" stands for the start of a run of Chinese characters.

Each output row is "word count score next count next count ...", where score is
the word's highest score in data.txt. Rows are sorted by byte value so that the
engine can binary-search the mapped file without parsing it at startup.
"""

import gzip
import sys

HEADER = "# format org.openvanilla.mcbopomofo.sorted\n"
START = "<s>"
TOTAL = "<total>"


def main(data_path, counts_path, out_path):
    scores = {}
    with open(data_path, encoding="utf-8") as f:
        for line in f:
            if line.startswith(("#", "_")):
                continue
            _, word, score = line.split()
            if word not in scores or float(score) > float(scores[word]):
                scores[word] = score

    rows = {}
    total = 0
    with gzip.open(counts_path, "rt", encoding="utf-8") as f:
        for line in f:
            word, *rest = line.rstrip("\n").split("\t")
            if word:
                # Words the dictionary no longer has can never be on the grid.
                row = None
                if word == START or word in scores:
                    row = rows[word] = [word, rest[0], scores.get(word, "0")]
                    total += int(rest[0]) if word != START else 0
            elif row is not None and rest[0] in scores:
                row += rest

    lines = [" ".join(row) for row in rows.values()]
    lines.append(f"{TOTAL} {total} 0")
    with open(out_path, "wb") as f:
        f.write(HEADER.encode())
        f.writelines(sorted((line + "\n").encode() for line in lines))


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
