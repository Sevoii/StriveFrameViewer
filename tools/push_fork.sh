#!/usr/bin/env bash
# Commit the Situation Library work and push it to your GitHub fork. Run from Git Bash.
#   ./tools/push_fork.sh <github-username> ["commit message"]
# Create the fork first: Fork button on https://github.com/Sevoii/StriveFrameViewer
set -euo pipefail

USER_NAME="${1:-}"
MESSAGE="${2:-Situation library: capture, training playback, Eddienput scripts, decks, companion app, setup guide}"
if [[ -z "$USER_NAME" ]]; then
  echo "Usage: ./tools/push_fork.sh <github-username> [\"commit message\"]" >&2
  exit 1
fi

cd "$(dirname "${BASH_SOURCE[0]}")/.."
BRANCH="$(git rev-parse --abbrev-ref HEAD)"
FORK_URL="https://github.com/$USER_NAME/StriveFrameViewer.git"

if [[ "$BRANCH" == "master" ]]; then
  echo "You're on master. Switch to your work branch first (git checkout replay-takeover)." >&2
  exit 1
fi

# The RE-UE4SS pin must stay on a commit that exists upstream, or nobody can clone the fork.
PIN_EXPECTED="69732ea26dcd01a8475be88eb93e81979a51a51c"
PIN_NOW="$(git -C RE-UE4SS rev-parse HEAD 2>/dev/null || echo none)"
if [[ "$PIN_NOW" != "$PIN_EXPECTED" ]]; then
  echo "Warning: RE-UE4SS is at $PIN_NOW, not $PIN_EXPECTED. Leaving the submodule pin out of this commit." >&2
fi

# Only the project's own files. build/ and local config are ignored by .gitignore.
git add -- StriveFrameData tools docs tests README.md .gitignore .gitattributes prereqs CMakeLists.txt

if git diff --cached --quiet; then
  echo "Nothing new to commit."
else
  echo "Committing on $BRANCH:"
  git diff --cached --stat | tail -n 15
  git commit -m "$MESSAGE"
fi

if git remote get-url fork >/dev/null 2>&1; then
  echo "Using remote 'fork': $(git remote get-url fork)"
else
  git remote add fork "$FORK_URL"
  echo "Added remote 'fork': $FORK_URL"
fi

git push -u fork "$BRANCH"
echo
echo "Pushed. Your branch: https://github.com/$USER_NAME/StriveFrameViewer/tree/$BRANCH"
