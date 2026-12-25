#!/bin/sh
# Puts the package version (year.month.day) in debian/changelog.
# If the first entry already has that version nothing changes; otherwise a
# new entry is added on top so the .deb carries the build date. The entry
# lists the commits since the previous release (tag v*), which are also the
# notes of the GitHub release. It needs the history with tags
# (actions/checkout with fetch-depth: 0); without it, it writes a generic line.
#
# Usage: .github/workflows/set-version.sh 2026.12.24
set -eu

version="$1"
changelog=debian/changelog
package=$(sed -n '1s/^\([^ ]*\) .*/\1/p' "$changelog")
current=$(sed -n '1s/^[^ ]* (\([^)]*\)).*/\1/p' "$changelog")
current=${current#*:}
current=${current%-*}

# Commits since the previous release, as changelog bullets (max. 76 columns)
changes() {
    prev=$(git describe --tags --abbrev=0 --match 'v*' --exclude "v$version" HEAD 2>/dev/null || true)
    if [ -n "$prev" ]; then
        git log --no-merges --reverse --format='%s' "$prev..HEAD" 2>/dev/null |
            awk '{
                n = split($0, w, " "); line = "  *"
                for (i = 1; i <= n; i++) {
                    if (length(line) + 1 + length(w[i]) > 76) { print line; line = "   " }
                    line = line " " w[i]
                }
                print line
            }'
    fi
}

if [ "$current" != "$version" ]; then
    entries=$(changes)
    [ -n "$entries" ] || entries="  * Automatic build of $version."
    {
        printf '%s (%s-1) unstable; urgency=medium\n\n' "$package" "$version"
        printf '%s\n\n' "$entries"
        printf ' -- Alvaro Samudio <alvarosamudio@protonmail.com>  %s\n\n' "$(date -R)"
        cat "$changelog"
    } > "$changelog.new"
    mv "$changelog.new" "$changelog"
fi

sed -n '1,/^ -- /p' "$changelog"
