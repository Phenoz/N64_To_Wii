# The frame a test's fast-forward runs to (script line "fastforward"): FF_MARGIN
# (m) frames before the earlier of its first screenshot and the last input
# (press, stick, poke) before that screenshot, so what the inputs set up
# happens at normal speed and drawn (Banjo-Kazooie's pause menu shows the
# frame drawn when it opens). Prints nothing when there is nothing to skip.
#   awk -v m=60 -f ff_frame.awk <script>
$1 == "shot" { if (shot == "" || $2 + 0 < shot) shot = $2 + 0 }
# (a script whose first screenshot comes late says where to stop before: menus
# with animations timed by the clock miss presses while fast-forwarding)
$1 == "#" && $2 == "ff-before:" { if (shot == "" || $3 + 0 < shot) shot = $3 + 0 }
$1 == "press" || $1 == "stick" || $1 == "poke" || $1 == "pokeb" { ev[++n] = $2 + 0 }
END {
    if (shot == "") exit
    end = shot
    for (i = 1; i <= n; i++) if (ev[i] < shot && ev[i] > last) last = ev[i]
    if (last != "" && last + 0 > 0 && last < end) end = last
    if (end - m > 0) print end - m
}
