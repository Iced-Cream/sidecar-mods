# SPDX-License-Identifier: GPL-3.0-or-later
"""Messages in a box on the Rytm's screen (services/library/msg_box.h), which the client mod shows as it shows the SRC view's picture;
and the pages that tell a computer's cable and the keys: USB-C and KEYS. The words are read off the screen."""
import crt
import pytest

from lib_world import NONE, needs_c
from test_library_pages import SIDECAR_CODE
from test_ring import Ring, text

pytestmark = needs_c
PICTURE = 0x7F
CLASS, OVERBRIDGE = 2, 3
DEVICE, BOX = 1, 2                                                # EXB_USB_C_SHOWS_*


class Box(Ring):
    """What box/msg_box.c does: a box that is offered comes up and is gone again."""

    def offered(self):
        n, self.had = getattr(self, "had", 0), len(self.told(b"PZ"))
        return self.had - n

    def up(self):
        """Its lines, off the glass."""
        self.tell(b"PZ\1"), self.glass.top(self.library, page=PICTURE)
        return lines(self.picture())

    def gone(self, seen=1):
        self.tell(bytes([*b"PZ", 2, seen])), self.glass.top(NONE)

    def heat(self, hot, temp=81, low=0, **kw):
        self.w.pi.board(hot=hot, temp_c=temp, low_mhz=low, **kw), self.w.run(2100)


@pytest.fixture
def x(tmp_path):
    return Box(tmp_path)


def lines(px):
    """Each line of small words there is, wherever it stands: a box's are centred."""
    dot = lambda c, r: px[16 * r + c // 8] >> (7 - c % 8) & 1      # noqa: E731
    out = []
    for y in (23, 29, 34):
        cols = [c for c in range(8, 120) if any(dot(c, r) for r in range(y, y + 5))]
        if cols:
            best = max((text(bytes(v ^ 0xFF for v in px), y, x0, (cols[-1] - x0) // 4 + 1) for x0 in range(cols[0] - 2, cols[0] + 1)), key=lambda t: -t.count("?"))
            out.append(best)
    return out


def test_a_key_of_the_touchscreens_names_its_page(x):
    x.press("NO")
    assert x.closed() and not x.offered()
    x.tell(b"PZ\0\7\0")                                          # REC
    assert x.offered() == 1
    assert x.up() == ["TOUCH: REC"]
    x.gone()
    x.tell(b"PZ\0\x08\1")
    assert x.offered() == 1 and x.up()[0].endswith(": NOT HERE NOW")


def test_the_heat_is_told_once_until_it_has_cooled(x):
    x.press("NO"), x.offered()
    x.heat(1)
    assert x.offered() == 1 and x.up() == ["SIDECAR RUNNING HOT", "SEE STATUS (UP+T10)"]
    x.gone(0), x.w.run(1500)                                      # refused: a page was up
    assert x.offered() == 1
    x.up(), x.gone(), x.w.run(3000)
    assert not x.offered()
    x.heat(0, 60), x.heat(1, 82, 600)
    assert x.offered() == 1 and x.up() == ["SOC 82C CLOCK LOWERED", "TO 600 MHZ (UP+T10)"]


def test_the_first_dropout_is_told_with_the_load(x):
    x.press("NO"), x.offered()
    x.heat(0, 50, load=(-1, 120, 873, 55), underruns=2)
    assert x.offered() == 1 and x.up() == ["SIDECAR AUDIO DROPOUT", "LOAD 87%  SEE STATUS"]
    x.gone(), x.heat(0, 50, underruns=9)
    assert not x.offered()


def test_a_mod_that_never_answers_is_offered_it_again(x):
    x.press("NO"), x.offered()
    x.heat(1)
    assert x.offered() == 1
    x.w.run(6000)
    assert x.offered() == 1


def words(px, y):
    """A line's words at the left and at the right, on the row under the cursor too."""
    if px[16 * (y - 1)] & 0x80:
        px = bytes(v ^ 0xFF for v in px)
    px = bytes(v ^ 0xFF for v in px)
    return text(px, y, 2, 22), text(px, y, 71, 14).split("  ")[-1].strip()


def column(x, n=3):
    px = x.picture()
    return [words(px, 11 + 7 * k) for k in range(n)]


def test_usb_c_has_its_mode_and_what_it_is_now(x):
    said = lambda: crt.lib().rt_test_usb_c(x.w.pi.rt)             # noqa: E731
    foot = lambda: text(x.picture(), 57, 2)                       # noqa: E731
    x.usb_c(CLASS, DEVICE)
    x.press("YES", *["UP"] * 20, *["DOWN"] * 16, "YES")
    assert x.on()[:2] == ("LIBRARY", "USB-C")
    assert [b for _, b in column(x)] == ["SET", "", "SIDECAR DEVICE"] and foot() == "YES: SET  NO: BACK"
    x.press("DOWN", "YES")
    assert foot() == "YES: OVERBRIDGE  NO: KEEP"                  # asked once
    before = said()
    x.press("YES")
    assert foot() == "OVERBRIDGE: AT RESTART" and before != OVERBRIDGE == said()
    assert [b for _, b in column(x)] == ["", "SET", "SIDECAR DEVICE"]   # (set, and still what it was)
    held = [words(x.picture(), y)[0] for y in (39, 46)]
    x.usb_c(OVERBRIDGE, BOX, os=1)
    assert [b for _, b in column(x)][1:] == ["SET", "THE BOX"]
    assert held == ["OS UPDATES HELD BACK", ""] and [words(x.picture(), y)[0] for y in (39, 46)] == ["ITS REQUESTS UNFILTERED"[:22], "OS UPDATES CAN REACH I"]


def test_keys_has_the_lists_rows(x):
    x.press("YES", *["UP"] * 20, *["DOWN"] * 18, "YES")
    seen = {}
    for _ in range(120):
        px = x.picture()
        seen.update({text(bytes(v ^ 0xFF for v in px), y, 2, 16).split("  ")[0]: 1 for y in range(11, 53, 7)})
        x.w.box.send("PAGE_INPUT", kind=2, code=0, value=64 + 3)
        x.w.run(100)
    has = lambda row: any(k.startswith(row) for k in seen)        # noqa: E731
    for row in ("UP+T1", "UP+SRC", "LIST: FUNC+YES", "LIST: RIGHT", "LIST: FUNC+L/R", "LIST: FUNC+UP", "FILE: RIGHT", "FILE: FUNC+YES", "FILE: KNOB H", "FILE: FUNC+RIGHT"):
        assert has(row), (row, seen)
    assert not has("LIST: FUNC+NO") and not has("UP+LEFT")
