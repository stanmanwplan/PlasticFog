#!/usr/bin/env bash
# Republish the docs: private repo HEAD -> public repo's branch documentation -> GitHub Pages.
set -e
MSG="${1:?usage: ./publish.sh \"commit message for the public repo\"}"
SITE="${PF_DOC_DIR:-$HOME/pf_doc}"
PUBLIC="${PF_PUBLIC_DIR:-$HOME/pf_public}"
cd "$SITE"
[ -z "$(git status --porcelain)" ] || { echo "ABORT: uncommitted changes in $SITE — commit first (publish snapshots HEAD)."; exit 1; }
[ -d "$PUBLIC/.git" ] || { echo "ABORT: $PUBLIC missing — re-stage per the flip sequence."; exit 1; }
[ "$(git -C "$PUBLIC" rev-parse --abbrev-ref HEAD)" = documentation ] || { echo "ABORT: $PUBLIC is not on the branch documentation — check it out first."; exit 1; }
[ -z "$(git -C "$PUBLIC" status --porcelain)" ] || { echo "ABORT: uncommitted changes in $PUBLIC — commit or remove them first."; exit 1; }
git -C "$PUBLIC" rm -r -q --ignore-unmatch -- .
git archive HEAD | tar -x -C "$PUBLIC"
rm -rf "$PUBLIC/_campaign"
cd "$PUBLIC"
git add -A
git commit -m "$MSG" || echo "(no changes to publish)"
git push origin documentation
source "$SITE/.venv/bin/activate"
mkdocs gh-deploy --force
