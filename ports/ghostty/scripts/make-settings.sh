#!/bin/bash
# Writes the Terminal's declaration of its settings, settings.json of
# the port, to standard output, from the directory of Ghostty's themes:
#
#   ports/ghostty/scripts/make-settings.sh THEMES > ports/ghostty/settings.json
#
# THEMES is where the build image has the themes,
# /opt/ghostty-themes/themes, or /usr/share/ghostty/themes of the
# exported image's root file system. The recipe runs it on the build
# image's and refuses a settings.json that differs, so run it again
# after a change to the list below or to the themes.
#
# The theme is a choice among the themes listed here, which WireOS's
# Settings app shows as cards, each with a preview: a drawing that
# WireOS defines as data, in fractions of a frame of 4:3
# (docs/unified-settings.md of WireOS). What a terminal looks like is
# the port's to say, not the Settings app's: the frame is the theme's
# background, then a prompt in its foreground, a listing whose words
# are in its ANSI colors, and a word selected, before the cursor.
#
# Each theme file is read for its background, foreground, cursor-color,
# selection-background, selection-foreground, and palette 0 to 7; what
# one does not set is Ghostty's default.
set -euo pipefail

# The themes, after Ghostty's own colors: those of Mac Terminal's
# profiles, then the dark and the light themes most used.
themes=(
    "Apple Classic" "Homebrew" "Man Page" "Novel" "Ocean" "Red Sands" "Grass" "Pro"
    "Dracula" "Nord" "Gruvbox Dark" "Catppuccin Mocha" "TokyoNight" "One Half Dark"
    "iTerm2 Solarized Dark" "Monokai Pro" "Rose Pine" "Kanagawa Wave" "GitHub Dark"
    "Night Owl" "Everforest Dark Hard" "Tomorrow Night"
    "Gruvbox Light" "Catppuccin Latte" "iTerm2 Solarized Light" "Rose Pine Dawn"
    "GitHub Light Default"
)

# Ghostty's colors, those of a theme that sets none: the background and
# the foreground of the port (THEME_DEFAULT_* in files/wireos), and the
# first eight colors of libghostty-vt's palette (src/terminal/color.zig).
default_background="#282c34"
default_foreground="#ffffff"
default_palette=("#1d1f21" "#cc6666" "#b5bd68" "#f0c674" "#81a2be" "#b294bb" "#8abeb7" "#c5c8c6")

die() {
    echo "make-settings.sh: $*" >&2
    exit 1
}

[ $# = 1 ] || {
    echo "usage: $0 THEMES" >&2
    exit 2
}
dir=$1
[ -d "$dir" ] && [ ! -L "$dir" ] || die "$dir is not a directory"

# The color that the theme file $1 gives the key $2, as #rrggbb in lower
# case, or $3 if it gives none; the last line of the key counts, as in
# Ghostty. $2 is a pattern of sed, and the palette's key ends in N=.
color() {
    local value
    value=$(sed -n "s/^$2 *= *#\\{0,1\\}\\([0-9A-Fa-f]\\{6\\}\\) *\$/\\1/p" "$1" | tail -n 1)
    if [ -n "$value" ]; then
        echo "#${value,,}"
    else
        echo "$3"
    fi
}

# The preview of a theme with the background $1, the foreground $2, the
# cursor $3, the selection's background $4 and foreground $5, and the
# palette's colors 0 to 7 after them. The text is monospace, 0.11 of the
# frame's height, a character some 0.05 of its width: three columns of
# words, at 0.06, 0.36, and 0.66.
preview() {
    local bg=$1 fg=$2 cursor=$3 sbg=$4 sfg=$5
    shift 5
    local -a p=("$@")
    local t='"size":0.11,"font":"monospace"'
    printf '[{"rect":[0,0,1,1],"color":"%s"}' "$bg"
    printf ',{"text":"user$ ls","at":[0.06,0.08],%s,"color":"%s"}' "$t" "$fg"
    printf ',{"text":"%s","at":[%s,0.3],%s,"color":"%s"}' \
        docs 0.06 "$t" "${p[4]}" lib 0.36 "$t" "${p[6]}" run 0.66 "$t" "${p[2]}"
    printf ',{"text":"%s","at":[%s,0.52],%s,"color":"%s"}' \
        todo 0.06 "$t" "${p[1]}" notes 0.36 "$t" "${p[3]}" art 0.66 "$t" "${p[5]}"
    printf ',{"text":"user$","at":[0.06,0.74],%s,"color":"%s"}' "$t" "$fg"
    printf ',{"rect":[0.36,0.73,0.16,0.15],"color":"%s"}' "$sbg"
    printf ',{"text":"vim","at":[0.36,0.74],%s,"color":"%s"}' "$t" "$sfg"
    printf ',{"rect":[0.52,0.74,0.045,0.13],"color":"%s"}]' "$cursor"
}

# The preview of the theme file $1.
theme_preview() {
    local file=$1 bg fg i
    local -a palette=()
    bg=$(color "$file" background "$default_background")
    fg=$(color "$file" foreground "$default_foreground")
    for i in 0 1 2 3 4 5 6 7; do
        palette+=("$(color "$file" "palette *= *$i" "${default_palette[i]}")")
    done
    # Ghostty selects by inverting what it has no colors for.
    preview "$bg" "$fg" "$(color "$file" cursor-color "$fg")" \
        "$(color "$file" selection-background "$fg")" \
        "$(color "$file" selection-foreground "$bg")" "${palette[@]}"
}

values='""'
titles='"Ghostty'\''s Colors"'
previews="        $(preview "$default_background" "$default_foreground" "$default_foreground" \
    "$default_foreground" "$default_background" "${default_palette[@]}")"
for theme in "${themes[@]}"; do
    [[ $theme =~ ^[A-Za-z0-9\ ]+$ ]] || die "the theme $theme is not of letters, digits, and spaces"
    file=$dir/$theme
    [ -f "$file" ] && [ ! -L "$file" ] || die "the theme $theme is not a regular file of $dir"
    values+=", \"$theme\""
    titles+=", \"$theme\""
    previews+=$',\n'"        $(theme_preview "$file")"
done

cat << END
{
  "app": "linux-ports/ghostty",
  "settings": [
    {
      "key": "fontSize",
      "title": "Font Size",
      "description": "The size of the terminal's text, in logical pixels.",
      "type": "integer",
      "minimum": 8,
      "maximum": 32,
      "default": 15
    },
    {
      "key": "theme",
      "title": "Theme",
      "description": "The colors of the terminal, from Ghostty's themes.",
      "type": "string",
      "enum": [$values],
      "enumTitles": [$titles],
      "enumPreviews": [
$previews
      ],
      "default": ""
    }
  ],
  "adapter": {
    "file": "/home/app/.config/ghostty/config",
    "format": "key-value",
    "names": { "fontSize": "font-size", "theme": "theme" }
  }
}
END
