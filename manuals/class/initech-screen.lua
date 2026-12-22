-- initech-screen.lua -- the characters of a screen capture beyond ASCII.
-- A capture (screens/replay.sh) holds the code page 437 characters of the
-- text screen as UTF-8: the line-drawing characters, and the arrows and other
-- pictures of codes below 32 as Unicode control pictures (screen_file.h of
-- the InitechBase screen_capture tool). \Screen draws them to fill the
-- character cell, so the boxes join as they do on the screen.
local M = {}

-- up, down, left, right; 1 a single line, 2 a double line
local lines = {
  [0x2500] = {0, 0, 1, 1}, [0x2502] = {1, 1, 0, 0},
  [0x250C] = {0, 1, 0, 1}, [0x2510] = {0, 1, 1, 0},
  [0x2514] = {1, 0, 0, 1}, [0x2518] = {1, 0, 1, 0},
  [0x251C] = {1, 1, 0, 1}, [0x2524] = {1, 1, 1, 0},
  [0x252C] = {0, 1, 1, 1}, [0x2534] = {1, 0, 1, 1}, [0x253C] = {1, 1, 1, 1},
  [0x2550] = {0, 0, 2, 2}, [0x2551] = {2, 2, 0, 0},
  [0x2554] = {0, 2, 0, 2}, [0x2557] = {0, 2, 2, 0},
  [0x255A] = {2, 0, 0, 2}, [0x255D] = {2, 0, 2, 0},
  [0x2560] = {2, 2, 0, 2}, [0x2563] = {2, 2, 2, 0},
  [0x2566] = {0, 2, 2, 2}, [0x2569] = {2, 0, 2, 2}, [0x256C] = {2, 2, 2, 2},
}
-- codes 24 to 27: arrows of the screen font; 16 and 17: pointers; 9: a ring
local glyphs = { [0x2418] = 0x2191, [0x2419] = 0x2193, [0x241A] = 0x2192, [0x241B] = 0x2190 }
local paths = {
  [0x2410] = "0.9 0 m 3.6 1.7 l 0.9 3.4 l f", [0x2411] = "3.6 0 m 0.9 1.7 l 3.6 3.4 l f",
  [0x2409] = "0.4 w 1 0.4 2.5 2.5 re S",
}

-- The cell in PDF units: 4.5 by 8.5 pt type, 7.5 on 8.5 Cursor, on a strut
-- of 0.7 and 0.3 of the line.
local bp = 72 / 72.27
local W, UP, DOWN = 4.5 * bp, 5.95 * bp, 2.55 * bp
local X, Y, G, T = W / 2, (UP - DOWN) / 2, 0.65, 0.4

local function draw(d)
  local out, h = {}, T / 2
  local function rect(x0, y0, x1, y1)
    out[#out + 1] = string.format("%.3f %.3f %.3f %.3f re", x0, y0, x1 - x0, y1 - y0)
  end
  local u, dn, l, r = d[1] > 0, d[2] > 0, d[3] > 0, d[4] > 0
  if math.max(d[1], d[2], d[3], d[4]) == 1 then
    if u or dn then rect(X - h, dn and -DOWN or Y - h, X + h, u and UP or Y + h) end
    if l or r then rect(l and 0 or X - h, Y - h, r and W or X + h, Y + h) end
    return table.concat(out, " ") .. " f"
  end
  -- The two lines of an arm stop at the near line of an arm they meet, or run
  -- on to the far line to close a corner; a line that runs through is opened
  -- where an arm leaves it.
  for _, s in ipairs({-1, 1}) do
    local side = s == -1 and l or s == 1 and r      -- an arm on this side
    local end_ = s == -1 and dn or s == 1 and u
    local x, y = X + s * G, Y + s * G
    if u and (not dn or side) then rect(x - h, side and Y + G - h or Y - G - h, x + h, UP) end
    if dn and (not u or side) then rect(x - h, -DOWN, x + h, side and Y - G + h or Y + G + h) end
    if u and dn and not side then rect(x - h, -DOWN, x + h, UP) end
    if l and (not r or end_) then rect(0, y - h, end_ and X - G + h or X + G + h, y + h) end
    if r and (not l or end_) then rect(end_ and X + G - h or X - G - h, y - h, W, y + h) end
    if l and r and not end_ then rect(0, y - h, W, y + h) end
  end
  return table.concat(out, " ") .. " f"
end

-- The TeX for code point c, or nil when a capture may not hold it.
function M.cell(c)
  if glyphs[c] then return "\\char" .. glyphs[c] .. "\\relax " end
  local p = paths[c]
  if not p and lines[c] then p = draw(lines[c]) end
  if not p then return nil end
  return "\\hbox to 0.6em{\\pdfextension literal{" .. p .. "}\\hss}"
end
return M
