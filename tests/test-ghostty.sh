# shellcheck shell=bash
# Sourced by tests/run.sh: the generator of ghostty's declaration of its
# settings, ports/ghostty/scripts/make-settings.sh, on themes made here.

# Makes a directory of themes, $case_dir/themes, with a file for each
# theme the generator lists, which sets nothing but where $1 says.
make_themes() {
    local theme
    mkdir -p "$case_dir/themes"
    sed -n '/^themes=(/,/^)/p' "$repository/ports/ghostty/scripts/make-settings.sh" |
        grep -o '"[^"]*"' | tr -d '"' | while read -r theme; do
        : > "$case_dir/themes/$theme"
    done
}

settings() {
    "$repository/ports/ghostty/scripts/make-settings.sh" "$@"
}

# The preview of the theme $1 in the declaration $2: its line.
preview_of() {
    local index
    index=$(grep -o '"enum": \[.*\]' <<< "$2" | grep -o '"[^"]*"' | tail -n +2 | grep -nx "\"$1\"" | cut -d: -f1)
    grep '^        \[' <<< "$2" | sed -n "${index}p"
}

test_ghostty_settings_draw_each_theme_with_its_colors() {
    make_themes
    cat > "$case_dir/themes/Dracula" << 'END'
background = 282A36
foreground = #f8f8f2
palette = 1=#ff5555
palette = 10=#00ff00
palette = 2=#50fa7b
palette = 4=#bd93f9
palette = 4 = #bd93f8
cursor-color = #aaaaaa
selection-background = #44475a
selection-foreground = #ffffff
# palette = 5=#123456
END
    local out dracula plain
    out=$(settings "$case_dir/themes")
    must_contain '"enum": ["", "Apple Classic", "Homebrew",' "$out"
    must_contain '"enumTitles": ["Ghostty'"'"'s Colors", "Apple Classic",' "$out"
    must_equal "$(grep -c '^        \[{"rect":\[0,0,1,1\]' <<< "$out")" 28
    dracula=$(preview_of Dracula "$out")
    # The frame, the prompt, the listing in the palette, the selection,
    # and the cursor; what the file does not set is Ghostty's.
    must_contain '[{"rect":[0,0,1,1],"color":"#282a36"},{"text":"user$ ls"' "$dracula"
    must_contain '"text":"docs","at":[0.06,0.3],"size":0.11,"font":"monospace","color":"#bd93f8"' "$dracula"
    must_contain '"text":"run","at":[0.66,0.3],"size":0.11,"font":"monospace","color":"#50fa7b"' "$dracula"
    must_contain '"text":"todo","at":[0.06,0.52],"size":0.11,"font":"monospace","color":"#ff5555"' "$dracula"
    must_contain '"text":"art","at":[0.66,0.52],"size":0.11,"font":"monospace","color":"#b294bb"' "$dracula"
    must_contain '{"rect":[0.36,0.73,0.16,0.15],"color":"#44475a"},{"text":"vim","at":[0.36,0.74],"size":0.11,"font":"monospace","color":"#ffffff"}' "$dracula"
    must_contain '{"rect":[0.52,0.74,0.045,0.13],"color":"#aaaaaa"}]' "$dracula"
    must_equal "$(grep -o '"text"' <<< "$dracula" | wc -l)" 9
    must_equal "$(grep -o '"rect"' <<< "$dracula" | wc -l)" 3
    must_equal "$(grep -o '"circle"' <<< "$dracula" | wc -l)" 0
    # A theme that sets nothing is drawn in Ghostty's colors, and its
    # selection inverts them.
    plain=$(preview_of Nord "$out")
    must_contain '"color":"#282c34"},{"text":"user$ ls","at":[0.06,0.08],"size":0.11,"font":"monospace","color":"#ffffff"}' "$plain"
    must_contain '{"rect":[0.36,0.73,0.16,0.15],"color":"#ffffff"},{"text":"vim","at":[0.36,0.74],"size":0.11,"font":"monospace","color":"#282c34"}' "$plain"
    must_equal "$(preview_of "" "$out")" "$plain"
}

test_ghostty_settings_refuse_a_theme_that_is_missing_or_a_link() {
    make_themes
    rm "$case_dir/themes/Nord"
    must_fail settings "$case_dir/themes"
    must_contain "the theme Nord is not a regular file"
    ln -s /etc/passwd "$case_dir/themes/Nord"
    must_fail settings "$case_dir/themes"
    must_contain "the theme Nord is not a regular file"
    must_fail settings "$case_dir/nothing"
    must_contain "is not a directory"
}

test_ghostty_settings_json_is_what_the_generator_makes_but_for_the_colors() {
    make_themes
    # The committed declaration, with every color as a theme that sets
    # none has it: what the generator makes of empty themes.
    local committed=$repository/ports/ghostty/settings.json
    must_equal "$(sed 's/"color":"#[0-9a-f]\{6\}"/"color":"#"/g' "$committed")" \
        "$(settings "$case_dir/themes" | sed 's/"color":"#[0-9a-f]\{6\}"/"color":"#"/g')"
}
