"""The voxel models of the units, for renders/units.py to draw.

    python renders/detailed.py dist/data <out folder> [unit ...]
    blender -b --python-exit-code 1 -P renders/units.py -- <out folder> voxels [unit ...]

Their size, proportions and colours are those of the game's map sprites; the parts that are
too small for those (wheels, links of the tracks, grilles, hatches) are after the pictures
of the briefings.  All in the game's pixels: x is forward, y left and z up.

Writes <unit>.cells.json: for each picture its cubes, with a palette entry for each side.
"""
import json
import math
import os
import sys

import numpy as np

import dune2

CUBE = 0.5                      # The side of a cube, in pixels.
SLOPE = 55                      # What the sprites of vehicles were drawn from.

GREYS = [0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86]
HOUSE = [0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96]
BLACK, LAMP = 0x0C, 0x0F


def darker(c, n):
    for ramp in (GREYS, HOUSE):
        if c in ramp:
            return ramp[min(max(ramp.index(c) + n, 0), len(ramp) - 1)]
    return c


class Model:
    def __init__(self, cube, half=12, low=-3, top=12):
        self.cube = cube
        n, m = round(2 * half / cube), round((top - low) / cube)
        self.origin = [-n * cube / 2, -n * cube / 2, low]
        side = (np.arange(n) + 0.5) * cube - n * cube / 2
        self.x, self.y, self.z = np.meshgrid(side, side, (np.arange(m) + 0.5) * cube + low, indexing="ij")
        self.solid = np.zeros(self.x.shape, bool)
        self.paint = np.zeros((*self.x.shape, 6), int)

    def put(self, where, colour, side=None):
        """Cubes with this palette entry on top and a darker one, or side, on their sides."""
        self.solid |= where
        side = darker(colour, 1) if side is None else side
        for i, c in enumerate((side, side, side, side, darker(side, 2), colour)):
            self.paint[..., i][where] = c

    def recolour(self, where, colour, faces=range(6)):
        for i in faces:
            self.paint[..., i][where & self.solid] = colour

    def cut(self, where):
        self.solid &= ~where

    def box(self, x0, x1, y0, y1, z0, z1, corner=0, edge=0, both=False):
        """A box; corner slants its upright edges and edge those of its top.  With both, its mirror image too."""
        y = abs(self.y) if both else self.y
        dx = np.minimum(self.x - x0, x1 - self.x)
        dy = np.minimum(y - y0, y1 - y)
        up = z1 - self.z
        res = (dx > 0) & (dy > 0) & (up > 0) & (self.z > z0)
        if corner:
            res &= dx + dy > corner
        if edge:
            res &= (dx + up > edge) & (dy + up > edge)
        return res

    def wheel(self, x, z, r, y0, y1):
        y = abs(self.y)
        dx, dz = abs(self.x - x), abs(self.z - z)
        return (y > y0) & (y < y1) & (np.maximum(np.maximum(dx, dz), (dx + dz) / 1.42) < r)

    def tracks(self, length, y0, y1, z0, z1, every=1.5, x=0.0):
        """Belts around their wheels, with a tooth on every other link, and the wheels in them."""
        r = (z1 - z0) / 2
        middle, end = (z0 + z1) / 2, length / 2 - r
        belt = self.box(x - end, x + end, y0, y1, z0, z1, both=True) | self.wheel(x + end, middle, r, y0, y1) | self.wheel(x - end, middle, r, y0, y1)
        self.put(belt, 0x84, 0x85)
        links = (np.floor(self.x / every * 2) % 2 == 0)
        self.recolour(belt & links, 0x83, (0, 1, 5))
        # The side has the wheels, set back in the belt.
        outer = abs(self.y) > y1 - 0.5
        self.cut(belt & outer & (self.box(x - end, x + end, 0, 99, z0 + 0.5, z1 - 0.5, both=True)
                                 | self.wheel(x + end, middle, r - 0.5, 0, 99) | self.wheel(x - end, middle, r - 0.5, 0, 99)))
        for w in (x - end, x + end):
            self.recolour(self.wheel(w, middle, r - 0.4, y1 - 1.1, y1), 0x83)
            self.recolour(self.wheel(w, middle, 0.6, y1 - 1.1, y1), 0x81)
        for w in np.arange(x - end + 2.5, x + end - 2, 2):
            self.recolour(self.wheel(w, middle - 0.2, 0.8, y1 - 1.1, y1), 0x83)

    def tyres(self, x, z, r, y0, y1):
        """A wheel on each side: a tyre with its treads, and a hub."""
        tyre = self.wheel(x, z, r, y0, y1)
        y = abs(self.y)
        tyre &= ~((y > y1 - 0.5) & ~self.wheel(x, z, r - 0.5, y0, y1))
        self.put(tyre, 0x84, 0x85)
        self.recolour(tyre & ((np.floor(self.x) + np.floor(self.z)) % 2 == 0) & ~self.wheel(x, z, r - 0.5, y0, y1), 0x86)
        self.recolour(self.wheel(x, z, 0.62 * r, y1 - 0.6, y1), 0x83, [2, 3])
        self.recolour(self.wheel(x, z, 0.6, y1 - 0.6, y1), 0x81, [2, 3])

    def cells(self):
        # All of them: units.py leaves out the sides that touch.
        index = np.argwhere(self.solid)
        paint = self.paint[tuple(index.T)]
        return [[i, c] for i, c in zip(index.tolist(), paint.tolist())], self.origin


def siege_body(cube):
    m = Model(cube)
    m.tracks(14.5, 3.0, 6.5, -2.5, 1.5)
    m.put(m.box(-6.5, 6.5, -3.5, 3.5, -1.0, 2.0), 0x94)                          # Between the tracks.
    # The hull hangs over the tracks: a skirt with its plates, and a deck with slanted edges.
    m.put(m.box(-7, 7, -6.5, 6.5, 1.0, 2.0, corner=2), 0x92, 0x93)
    m.put(m.box(-7, 7, -6.5, 6.5, 2.0, 3.5, corner=3, edge=1.6), 0x91, 0x92)
    m.recolour(m.box(-5, 5, -4.5, 4.5, 3.0, 3.5), 0x90, [5])
    for x in (-3, 0, 3):
        m.recolour((abs(m.x - x) < 0.26) & (abs(m.y) > 5.4) & (m.z > 1) & (m.z < 2.6), 0x95)
    m.put(m.box(-4.5, 4.5, 6.4, 7.0, 1.0, 1.5, both=True), 0x82, 0x83)           # A rail along the skirt.
    # Guards over the four ends of the tracks, and lamps in the front ones.
    for a, b in ((5.0, 7.5), (-7.5, -5.0)):
        m.put(m.box(a, b, 3.5, 6.5, 1.0, 2.0, corner=1, both=True), 0x82, 0x83)
    m.put(m.box(7.0, 7.6, 4.0, 5.0, 1.5, 2.0, both=True), LAMP, LAMP)
    # Behind: the engine under a grille, and exhausts.
    m.put(m.box(-7.0, -4.5, -2.5, 2.5, 2.0, 3.5, edge=0.6), 0x83)
    m.recolour(m.box(-6.5, -4.5, -2.0, 2.0, 3.0, 3.5) & (np.floor(m.x / 0.5) % 2 == 0), 0x86, [5])
    m.put(m.box(-8.0, -6.5, 1.5, 2.5, 1.0, 2.0, both=True), 0x82)
    m.recolour(m.box(-8.0, -7.5, 1.5, 2.5, 1.0, 2.0, both=True), BLACK, [0])
    m.put(m.box(3.8, 5.3, 3.0, 4.5, 3.0, 4.0), 0x91)                             # The driver's hatch.
    m.recolour(m.box(5.0, 5.3, 3.0, 4.5, 3.4, 4.0), 0x86, [1])
    return m.cells()


def siege_turret(cube):
    m = Model(cube)
    round_ = lambda r, z0, z1, x=-0.5: m.box(x - r, x + r, -r, r, z0, z1, corner=0.6 * r)
    m.put(round_(3.0, 3.0, 4.0), 0x85)                                           # The ring it turns on.
    m.put(round_(4.5, 4.0, 5.0), 0x82, 0x83)
    m.put(round_(4.0, 5.0, 5.5), 0x82, 0x82)
    m.put(round_(3.5, 5.5, 6.5), 0x80, 0x81)
    m.put(m.box(-6.0, -4.0, -2.0, 2.0, 4.0, 5.5, corner=0.6), 0x82, 0x83)        # A bin behind it.
    m.recolour(m.box(-5.5, -4.5, -1.5, 1.5, 5.0, 5.5), 0x84, [5])
    # Mantlet and two barrels, each with a sleeve and a muzzle.
    m.put(m.box(2.5, 4.5, -2.5, 2.5, 4.0, 6.5, edge=0.6), 0x82, 0x83)
    for y0, y1 in ((0.5, 2.0),):
        m.put(m.box(4.0, 6.0, y0 - 0.0, y1, 4.5, 6.0, both=True), 0x80, 0x82)
        m.put(m.box(6.0, 9.0, y0, y1, 4.5, 6.0, both=True), 0x81, 0x83)
        m.recolour(m.box(6.0, 6.5, y0, y1, 4.5, 6.0, both=True), 0x84)
        m.put(m.box(8.0, 9.5, y0, y1, 4.5, 6.0, both=True), 0x80, 0x82)
        m.recolour(m.box(9.0, 9.5, y0, y1, 4.5, 6.0, both=True), BLACK, [1])
    m.recolour(m.box(4.0, 9.5, -0.5, 0.5, 4.0, 6.0), 0x85)
    m.put(m.box(4.0, 5.5, -0.5, 0.5, 4.5, 5.5), 0x85)
    # Hatch, sight, and a line between the plates of the roof.
    m.recolour((abs(m.x - 1.75) < 0.26) & (abs(m.y) < 3) & (m.z > 6), 0x82, [5])
    m.put(m.box(-3.0, -0.5, 0.0, 2.5, 6.5, 7.0, corner=0.8), 0x82, 0x84)
    m.recolour(m.box(-2.5, -1.0, 0.5, 2.0, 6.5, 7.0), 0x81, [5])
    m.put(m.box(0.0, 1.0, -2.5, -1.5, 6.5, 7.5), 0x83)
    m.recolour(m.box(0.5, 1.0, -2.5, -1.5, 7.0, 7.5), 0x7D, [1])
    for x in (-2.5, -1.5, -0.5):
        m.recolour(m.box(x, x + 0.5, 4.0, 5.0, 4.0, 5.0, both=True), 0x86, [2, 3])
    return m.cells()


def tank_body(cube):
    m = Model(cube)
    m.tracks(13, 3.5, 6.0, -2.0, 2.0)
    # Between the tracks, slanting down in front.
    m.put(m.box(-6.0, 6.0, -3.5, 3.5, -1.0, 2.5) & (m.x + m.z < 7.0) & (m.z - m.x < 7.5), 0x91, 0x93)
    m.recolour(m.box(-3.5, 4.5, -2.5, 2.5, 2.0, 2.5), 0x90, [5])
    m.recolour((abs(m.x - 4.25) < 0.26) & (abs(m.y) < 3.5), 0x93, [5])
    # A guard over each track, with bins on it.
    m.put(m.box(-5.5, 5.5, 3.5, 6.0, 2.0, 2.5, both=True), 0x82, 0x83)
    m.recolour(m.box(-5.0, 5.0, 4.5, 5.5, 2.0, 2.5, both=True), 0x81, [5])
    for x in (-3.0, 0.5, 3.5):
        m.recolour((abs(m.x - x) < 0.26) & m.box(-5.5, 5.5, 3.5, 6.0, 2.0, 2.5, both=True), 0x84, [2, 3, 5])
    m.put(m.box(-2.5, 0.0, 4.5, 6.0, 2.5, 3.0, both=True), 0x82, 0x84)
    m.put(m.box(-5.0, 4.5, 5.9, 6.5, 1.0, 2.0, both=True), 0x93, 0x94)           # The skirt, in the house's colours.
    for x in (-2.5, 0, 2.5):
        m.cut((abs(m.x - x) < 0.26) & (abs(m.y) > 6.0) & (m.z > 0.9))
    # The engine under a grille, exhausts, and lamps in front.
    m.put(m.box(-6.0, -3.5, -2.5, 2.5, 2.0, 3.0, edge=0.6), 0x83)
    m.recolour(m.box(-5.5, -3.5, -2.0, 2.0, 2.5, 3.0) & (np.floor(m.x / 0.5) % 2 == 0), 0x86, [5])
    m.put(m.box(-7.0, -5.5, 1.5, 2.5, 0.5, 1.5, both=True), 0x83)
    m.recolour(m.box(-7.0, -6.5, 1.5, 2.5, 0.5, 1.5, both=True), BLACK, [0])
    m.put(m.box(5.0, 6.0, 2.0, 3.0, 1.5, 2.5, both=True), 0x82, 0x83)
    m.recolour(m.box(5.5, 6.0, 2.0, 3.0, 1.5, 2.5, both=True), LAMP, [1])
    return m.cells()


def tank_turret(cube):
    m = Model(cube)
    m.put(m.box(-3.0, 2.0, -2.0, 2.0, 2.5, 3.5, corner=1.5), 0x85)
    # A wedge: narrow in front, wide and longer behind.
    y = abs(m.y)
    wedge = (m.x > -5.0) & (m.x < 3.0) & (y < 3.5) & (y + m.x * 0.5 < 3.2) & (y - m.x < 7.0) & (m.z > 3.0)
    m.put(wedge & (m.z < 4.5), 0x82, 0x83)
    m.put(wedge & (m.z < 5.5) & (m.x > -4.5) & (m.x < 2.5) & (y < 2.5) & (m.x + m.z < 7.0), 0x80, 0x81)
    m.recolour(m.box(-4.5, -3.5, -2.5, 2.5, 5.0, 5.5) & (np.floor(m.y / 0.5) % 2 == 0), 0x84, [5])
    for x in (-2.5, -1.5, -0.5):
        m.recolour((m.x > x) & (m.x < x + 0.5) & (y > 2.5) & (m.z > 3.5) & (m.z < 4.5), 0x86, [2, 3, 5])
    # The gun: a shield, the barrel, and a muzzle brake.
    m.put(m.box(2.0, 3.5, -1.5, 1.5, 3.0, 5.0, edge=0.6), 0x82, 0x83)
    m.put(m.box(3.5, 9.0, -0.5, 0.5, 3.5, 4.5), 0x82, 0x84)
    m.put(m.box(3.5, 5.0, -1.0, 1.0, 3.5, 4.5), 0x81, 0x83)
    m.put(m.box(7.5, 9.0, -1.0, 1.0, 3.5, 4.5), 0x83, 0x84)
    m.recolour(m.box(8.0, 8.5, -1.0, 1.0, 3.5, 4.5), 0x86)
    m.recolour(m.box(8.5, 9.0, -0.5, 0.5, 3.5, 4.5), BLACK, [1])
    # Hatch, sight and aerial.
    m.put(m.box(-2.5, -0.5, 0.0, 2.0, 5.5, 6.0, corner=0.6), 0x82, 0x84)
    m.recolour(m.box(-2.0, -1.0, 0.5, 1.5, 5.5, 6.0), 0x81, [5])
    m.put(m.box(0.0, 1.0, -1.5, -0.5, 5.5, 6.0), 0x83)
    m.recolour(m.box(0.5, 1.0, -1.5, -0.5, 5.5, 6.0), 0x7D, [1])
    m.put(m.box(-4.0, -3.5, -2.5, -2.0, 5.0, 8.0), 0x84)
    return m.cells()


def devastator_body(cube):
    m = Model(cube)
    m.tracks(15, 3.5, 6.5, -2.5, 2.0)
    m.put(m.box(-7, 7, -4, 4, -1.5, 2.0, edge=1), 0x94)
    # The hull over the tracks in two steps, the front one lower with the window in it.
    m.put(m.box(-7.5, 7.0, -6.5, 6.5, 1.0, 3.0, corner=2, edge=0.6), 0x92, 0x93)
    m.put(m.box(-7.0, 5.0, -6.0, 6.0, 3.0, 4.5, corner=2.5, edge=1.1), 0x90, 0x92)
    m.recolour(m.box(-7.0, 5.0, -6.0, 6.0, 4.0, 4.5) & ((abs(m.y) > 4.5) | (m.x < -5.5)), 0x91, [5])
    m.put(m.box(4.0, 6.5, -3.5, 3.5, 3.0, 4.0, corner=0.6, edge=1.1), 0x02, 0x02)
    m.recolour(m.box(4.0, 6.5, -0.25, 0.3, 3.0, 4.0), 0x94)
    m.put(m.box(6.5, 7.5, 3.5, 5.0, 2.0, 3.0, both=True), 0x82, 0x83)
    m.recolour(m.box(7.0, 7.5, 3.5, 5.0, 2.0, 3.0, both=True), LAMP, [1])
    # Plates along the skirt, and slots in it.
    m.put(m.box(-5.5, 5.0, 6.4, 7.0, 1.5, 2.5, both=True), 0x91, 0x93)
    for x in (-3.5, -0.5, 2.5):
        m.cut((abs(m.x - x) < 0.26) & (abs(m.y) > 6.5) & (m.z > 1))
    # Grilles on both sides of the turret, and the engine behind it.
    m.put(m.box(-4.0, 0.0, 4.4, 5.5, 4.0, 5.0, both=True), 0x83)
    m.recolour(m.box(-3.5, -0.5, 4.4, 5.5, 4.5, 5.0, both=True) & (np.floor(m.x / 0.5) % 2 == 0), 0x86, [5])
    m.put(m.box(-8.0, -6.0, 1.5, 3.5, 1.5, 3.5, both=True), 0x82, 0x83)
    m.recolour(m.box(-8.0, -7.5, 2.0, 3.0, 2.0, 3.0, both=True), BLACK, [0])
    return m.cells()


def devastator_turret(cube):
    m = Model(cube)
    m.put(m.box(-4.5, 3.0, -3.5, 3.5, 4.0, 5.0, corner=1.5), 0x86)
    m.put(m.box(-5.5, 3.5, -4.5, 4.5, 5.0, 7.0, corner=1.6), 0x91, 0x93)
    m.put(m.box(-5.0, 3.0, -4.0, 4.0, 7.0, 8.0, corner=1.6, edge=0.6), 0x90, 0x92)
    m.recolour(m.box(-5.0, 3.0, 2.0, 2.5, 7.5, 8.0, both=True), 0x93, [5])
    m.recolour(m.box(-5.0, 3.0, -4.0, 4.0, 7.5, 8.0) & (abs(m.x + 2.75) < 0.26), 0x93, [5])
    m.put(m.box(-2.0, 0.5, -1.5, 1.5, 8.0, 8.5, corner=0.6), 0x92, 0x94)
    m.put(m.box(0.0, 0.5, -0.5, 0.5, 8.0, 9.0), 0x83)
    m.recolour(m.box(0.0, 0.5, -0.5, 0.5, 8.5, 9.0), 0x02, [1])
    for x in (-3.5, -2.5, -1.5):
        m.recolour(m.box(x, x + 0.5, 4.0, 4.5, 5.5, 6.5, both=True), 0x86, [2, 3])
    m.put(m.box(-6.0, -5.0, -2.5, 2.5, 5.0, 7.0, edge=0.6), 0x93)
    # Two plasma guns, with rings.
    m.put(m.box(3.0, 4.5, 0.5, 3.0, 5.0, 7.5, edge=0.6, both=True), 0x83)
    m.put(m.box(4.5, 9.5, 1.0, 2.5, 5.5, 7.0, both=True), 0x80, 0x82)
    for x in (5.0, 7.0):
        m.recolour(m.box(x, x + 0.5, 0, 9, 5.0, 7.5, both=True), 0x84)
    m.put(m.box(8.5, 9.5, 0.5, 3.0, 5.0, 7.5, both=True, edge=0.6), 0x82, 0x83)
    m.recolour(m.box(9.0, 9.5, 1.0, 2.5, 5.5, 7.0, both=True), BLACK, [1])
    return m.cells()


def launcher_turret(cube):
    m = Model(cube)
    m.put(m.box(-2.0, 2.0, -2.0, 2.0, 2.5, 3.5, corner=1.1), 0x84)
    m.put(m.box(-1.5, 1.5, -1.0, 1.0, 3.5, 5.5), 0x85)
    # Two packs of rockets, tipped up.
    rise = np.floor((m.x + 4.5) / 2.5) * 0.5 - 0.5
    z, y = m.z - rise, abs(m.y)
    pack = (m.x > -4.5) & (m.x < 4.0) & (y > 1.0) & (y < 4.0) & (z > 4.0) & (z < 6.5)
    m.put(pack & ((y - 1.0 + 6.5 - z > 0.6) & (4.0 - y + 6.5 - z > 0.6)), 0x81, 0x83)
    m.recolour(pack & (y > 1.5) & (y < 3.5), 0x80, [5])
    for x in (-3.0, 2.5):
        m.recolour(pack & (m.x > x) & (m.x < x + 0.5), 0x84)
    m.recolour(pack & (m.x > 3.5), 0x86, [1])
    # Their noses, and the flames' way out behind.
    for a, b in ((1.5, 2.0), (3.0, 3.5)):
        for c, d in ((4.5, 5.0), (5.5, 6.0)):
            m.put((m.x > 3.9) & (m.x < 5.0) & (y > a) & (y < b) & (z > c - 0.5) & (z < d - 0.5), LAMP, LAMP)
    m.recolour(pack & (m.x < -4.0) & (y > 1.5) & (y < 3.5), BLACK, [0])
    m.put((abs(m.x) < 1.0) & (y < 1.1) & (m.z > 4.5) & (m.z < 6.0), 0x84)
    return m.cells()


def sonic_turret(cube):
    m = Model(cube)
    m.put(m.box(-3.5, 2.0, -2.5, 2.5, 2.5, 3.5, corner=1.5), 0x84)
    m.put(m.box(-4.0, 1.0, -2.5, 2.5, 3.5, 5.0, corner=1.6, edge=0.6), 0x81, 0x83)
    m.put(m.box(-3.0, 1.0, -1.5, 1.5, 5.0, 6.5, corner=1.1, edge=0.6), 0x80, 0x82)
    for x in (-3.0, -2.0, -1.0):
        m.recolour(m.box(x, x + 0.5, 1.5, 3.0, 3.5, 4.5, both=True), 0x86, [2, 3])
    # The dish, tipped up: a bowl of rings, brighter to the edge, with a horn in the middle.
    middle = 6.0
    r = np.maximum(np.maximum(abs(m.y), abs(m.z - middle)), (abs(m.y) + abs(m.z - middle)) / 1.42)
    front = 1.75 + 0.18 * r ** 2 - 0.25 * (m.z - middle)
    bowl = (r < 4.0) & (m.x > front - 0.8) & (m.x < front + 0.3)
    m.put(bowl, 0x5C, 0x5E)
    for ring, c in ((4.0, 0x70), (3.4, 0x5C), (2.5, 0x5E), (1.5, 0x60)):
        m.recolour(bowl & (r < ring), c, [1])
    m.recolour(bowl & (r > 3.3), 0x70)
    m.put((m.x > 1.5) & (m.x < 4.5) & (abs(m.y) < 0.5) & (abs(m.z - middle) < 0.5), 0x83)
    m.put((m.x > 4.0) & (m.x < 5.0) & (abs(m.y) < 0.5) & (abs(m.z - middle) < 0.5), 0x70, 0x70)
    return m.cells()


def trike(cube):
    m = Model(cube)
    m.tyres(-3.5, 0.0, 2.6, 3.0, 6.0)
    m.tyres(5.0, -0.25, 2.3, -1, 1.5)
    m.put(m.box(-4.0, -3.0, -3.5, 3.5, -0.5, 0.5), 0x84)                         # The axle.
    m.put(m.box(-6.0, 3.5, -2.5, 2.5, 0.0, 2.5, corner=1.6), 0x92, 0x93)
    m.put(m.box(-5.5, 2.5, -2.0, 2.0, 2.5, 3.5, corner=1.1, edge=0.6), 0x91, 0x92)
    # A fork and a guard for the wheel in front.
    m.put(m.box(2.5, 5.5, 1.5, 2.0, 0.0, 2.0, both=True), 0x81, 0x83)
    m.put(m.box(2.5, 6.0, -1.5, 1.5, 2.0, 2.5), 0x92, 0x93)
    m.put(m.box(3.0, 5.0, -1.0, 1.0, 2.5, 3.0), 0x90, 0x92)
    # The engine, the seat and the windscreen.
    m.put(m.box(-6.0, -3.5, -1.5, 1.5, 3.0, 4.5, edge=0.6), 0x83)
    m.recolour(m.box(-5.5, -4.0, -1.0, 1.0, 4.0, 4.5) & (np.floor(m.x / 0.5) % 2 == 0), 0x86, [5])
    m.put(m.box(-3.5, 1.5, -1.5, 1.5, 3.5, 5.0, corner=0.6, edge=1.1), 0x80, 0x82)
    m.recolour(m.box(-3.5, 1.5, -9, 9, 3.5, 4.5) & (m.x > 0), 0xAD)
    m.put(m.box(1.0, 2.5, -1.5, 1.5, 3.0, 4.0, edge=0.6), 0xAD, 0xA3)
    # A gun on each side, and exhausts.
    m.put(m.box(0.0, 3.0, 2.5, 3.5, 1.5, 2.5, both=True), 0x82, 0x84)
    m.put(m.box(3.0, 5.5, 2.5, 3.0, 2.0, 2.5, both=True), 0x80, 0x82)
    m.put(m.box(-7.0, -5.5, 0.5, 1.5, 1.0, 2.0, both=True), 0x82)
    m.recolour(m.box(-7.0, -6.5, 0.5, 1.5, 1.0, 2.0, both=True), BLACK, [0])
    return m.cells()


def quad(cube):
    m = Model(cube)
    for x in (-4.25, 4.25):
        m.tyres(x, 0.0, 2.6, 3.5, 6.5)
        m.put(m.box(x - 0.5, x + 0.5, -4.0, 4.0, -0.5, 0.5), 0x84)
        m.put(m.box(x - 1.5, x + 1.5, 3.0, 5.5, 2.5, 3.0, both=True), 0x92, 0x93)     # Mudguards.
    m.put(m.box(-6.5, 6.0, -3.0, 3.0, 0.0, 2.5, corner=1.1), 0x92, 0x93)
    m.put(m.box(-2.0, 2.0, -4.0, 4.0, 0.0, 1.5, edge=0.6), 0x93, 0x94)
    m.put(m.box(-6.0, 5.5, -2.5, 2.5, 2.5, 3.5, corner=0.6, edge=1.1), 0x91, 0x92)
    m.put(m.box(-6.5, -4.0, -2.0, 2.0, 3.0, 4.5, edge=0.6), 0x83)
    m.recolour(m.box(-6.0, -4.5, -1.5, 1.5, 4.0, 4.5) & (np.floor(m.x / 0.5) % 2 == 0), 0x86, [5])
    m.put(m.box(-4.0, 2.0, -2.0, 2.0, 3.5, 5.0, corner=0.6, edge=1.1), 0x80, 0x82)
    m.recolour(m.box(-4.0, 2.0, -9, 9, 4.0, 5.0) & (abs(m.x + 1.25) < 0.26), 0x83)
    m.put(m.box(1.5, 3.5, -2.0, 2.0, 3.0, 4.5, edge=1.1), 0xAD, 0xA3)
    # Two guns over the bonnet, lamps and exhausts.
    m.put(m.box(2.0, 4.0, 1.0, 2.0, 3.5, 4.5, both=True), 0x82, 0x84)
    m.put(m.box(4.0, 7.5, 1.0, 1.5, 3.5, 4.0, both=True), 0x80, 0x82)
    m.recolour(m.box(7.0, 7.5, 1.0, 1.5, 3.5, 4.0, both=True), BLACK, [1])
    m.recolour(m.box(5.5, 6.0, 1.0, 2.0, 1.0, 2.0, both=True), LAMP, [1])
    m.put(m.box(-7.0, -6.0, 1.5, 2.5, 1.0, 2.0, both=True), 0x82)
    m.recolour(m.box(-7.0, -6.5, 1.5, 2.5, 1.0, 2.0, both=True), BLACK, [0])
    return m.cells()


def harvester(cube):
    m = Model(cube, 13)
    # A pair of tracks on each side.
    for a, b in ((-9.0, -0.5), (0.5, 8.5)):
        m.tracks(b - a, 4.5, 7.5, -0.5, 3.0, x=(a + b) / 2)
    m.put(m.box(-9.5, 8.5, -5.0, 5.0, 0.5, 3.0), 0x95)
    m.put(m.box(-10.0, 7.5, -7.0, 7.0, 2.5, 6.0, corner=2), 0x92, 0x94)
    # The hold: ribs on its sides, and doors on its roof.
    hold = m.box(-10.0, 3.0, -7.0, 7.0, 6.0, 8.5, corner=2, edge=2.6)
    m.put(hold, 0x91, 0x92)
    m.recolour(hold & m.box(-8.5, 2.0, -4.0, 4.0, 8.0, 8.5), 0x90, [5])
    for x in (-7.5, -5.0, -2.5, 0.0):
        m.put(m.box(x, x + 0.5, 6.9, 7.5, 3.0, 6.0, both=True), 0x93, 0x94)
        m.recolour(hold & (m.x > x) & (m.x < x + 0.5), 0x93)
    m.recolour(hold & (abs(m.y) < 0.3), 0x94, [5])
    m.put(m.box(-7.0, 1.0, 2.0, 2.5, 8.5, 9.0, both=True), 0x82, 0x84)            # Rails.
    # The cab, behind a gap, with its two windows.
    m.put(m.box(3.5, 8.5, -6.5, 6.5, 2.5, 7.0, corner=3, edge=1.6), 0x91, 0x93)
    m.recolour(m.box(3.5, 7.5, -4.0, 4.0, 6.5, 7.0), 0x90, [5])
    m.put(m.box(6.0, 7.5, 1.5, 4.0, 6.0, 7.5, edge=0.6, both=True), 0x0B, 0x7D)
    m.put(m.box(4.0, 5.0, -1.0, 1.0, 7.0, 8.0), 0x82, 0x83)
    # Its mouth: a scoop low in front, with teeth.
    m.put(m.box(7.5, 10.5, -4.0, 4.0, 1.0, 5.0) & (m.x + m.z < 13.0) & (abs(m.y) + m.x < 13.0), 0x92, 0x94)
    m.put(m.box(8.0, 11.0, -4.5, 4.5, 0.0, 1.5), 0x83, 0x84)
    m.recolour(m.box(8.0, 11.0, -4.5, 4.5, 0.0, 1.5) & (np.floor(m.y) % 2 == 0), 0x81, [1, 5])
    m.recolour(m.box(8.0, 8.5, 4.5, 5.5, 3.0, 4.0, both=True), LAMP, [1])
    m.put(m.box(8.0, 9.0, 4.0, 5.0, 3.0, 4.0, both=True), LAMP, LAMP)
    # Behind: the door of the hold, and exhausts.
    m.put(m.box(-10.5, -9.9, -4.0, 4.0, 3.0, 7.0, edge=0.6), 0x93, 0x94)
    m.recolour(m.box(-10.5, -9.9, -4.0, 4.0, 3.0, 7.0) & (np.floor(m.z) % 2 == 0), 0x83, [0])
    m.put(m.box(-9.0, -8.0, 4.5, 5.5, 6.0, 9.0, both=True), 0x83)
    m.recolour(m.box(-9.0, -8.0, 4.5, 5.5, 8.5, 9.0, both=True), 0x86, [5])
    return m.cells()


def mcv(cube):
    m = Model(cube, 14)
    for x in (-9.0, -4.0, 4.0, 9.0):
        m.tyres(x, 0.0, 2.3, 4.5, 7.5)
        m.put(m.box(x - 0.5, x + 0.5, -5.0, 5.0, -0.5, 0.5), 0x84)
    m.put(m.box(-11.5, 11.5, -4.0, 4.0, 0.0, 2.5), 0x93, 0x94)
    m.put(m.box(-12.0, 11.5, -6.0, 6.0, 2.5, 3.5, corner=1.6), 0x91, 0x93)
    m.put(m.box(-1.5, 1.5, 5.0, 7.0, 1.0, 3.0, both=True, edge=0.6), 0x82, 0x84)  # Tanks between the wheels.
    for x in (-9.0, -4.0, 4.0, 9.0):
        m.recolour(m.box(x - 1.5, x + 1.5, 4.5, 6.0, 3.0, 3.5, both=True), 0x90, [5])
    # In front the cab, with its windscreen.
    m.put(m.box(7.0, 11.5, -4.0, 4.0, 3.5, 6.0, corner=1.1, edge=1.1), 0x91, 0x92)
    m.recolour(m.box(9.9, 11.5, -3.5, 3.5, 4.5, 5.5), 0x0B, [1])
    m.recolour(m.box(9.5, 11.5, -3.0, 3.0, 5.0, 5.9), 0x0B, [1, 5])
    m.put(m.box(7.5, 9.0, 1.0, 3.0, 6.0, 6.5, both=True), 0x83)
    m.recolour(m.box(11.0, 11.5, 3.0, 4.0, 2.5, 3.5, both=True), LAMP, [1])
    # What it unfolds into: crates on the bed.
    m.put(m.box(0.5, 6.5, -4.5, 4.5, 3.5, 5.0, edge=0.6), 0x92, 0x93)
    for x in (2.25, 4.25):
        m.recolour((abs(m.x - x) < 0.26) & m.box(0.5, 6.5, -4.5, 4.5, 3.5, 5.0), 0x94)
    m.recolour(m.box(1.0, 6.0, 1.5, 3.5, 4.5, 5.0, both=True), 0x90, [5])
    # Behind the crane: its house, and a boom of lattice going up over the cab.
    m.put(m.box(-10.5, -4.0, -3.5, 3.5, 3.5, 4.0, corner=1.6), 0x84)
    m.put(m.box(-11.0, -4.5, -3.5, 3.5, 4.0, 6.5, corner=1.6, edge=1.1), 0x80, 0x82)
    m.recolour(m.box(-10.0, -8.0, -2.0, 2.0, 6.0, 6.5) & (np.floor(m.x / 0.5) % 2 == 0), 0x85, [5])
    m.put(m.box(-6.0, -4.0, 1.0, 3.0, 5.5, 7.0, edge=0.6), 0x0B, 0x7D)
    up = np.floor((m.x + 6.0) / 2.0) * 0.5 + 6.5
    along = (m.x > -6.0) & (m.x < 6.5)
    y = abs(m.y)
    for a, b in ((0.0, 0.5), (1.0, 1.5)):
        m.put(along & (y > 0.5) & (y < 1.0) & (m.z > up + a) & (m.z < up + b), 0x80, 0x82)
    m.put(along & (y < 1.0) & (np.floor(m.x) % 2 == 0) & (m.z > up) & (m.z < up + 0.5), 0x82, 0x84)
    m.put(along & (y > 0.5) & (y < 1.0) & (np.floor(m.x) % 2 == 0) & (m.z > up) & (m.z < up + 1.0), 0x83)
    m.put(m.box(6.0, 7.5, -1.0, 1.0, 9.0, 11.0), 0x81, 0x83)
    m.put(m.box(6.5, 7.0, -0.25, 0.3, 7.0, 9.0), 0x85)
    m.put(m.box(6.0, 7.5, -0.5, 0.5, 6.5, 7.5), 0x70, 0x5C)
    return m.cells()


# ---- Aircraft: their sprites are from above only, so what is below the outline is made up --------
FLY = 9.0


def carryall(cube, loaded=False):
    m = Model(cube, 13, 0, 15)
    if loaded:
        # What is carried, in a sling.
        m.put(m.box(-8.0, 8.0, -6.5, 6.5, 3.0, 7.0, corner=1.6, edge=1.1), 0x92, 0x93)
        m.recolour(m.box(-6.5, 6.5, -5.0, 5.0, 6.5, 7.0), 0x91, [5])
        for x in (-5.0, 0.0, 5.0):
            m.recolour(m.box(x, x + 0.5, -9, 9, 3.0, 7.0), 0x84)
        m.recolour(m.box(-8, 8, -9, 9, 3.0, 4.0), 0x95, range(5))
    # The long body, a head hanging in front.
    spine = m.box(-7.0, 5.0, -1.5, 1.5, 8.0, 11.0, edge=1.1)
    m.put(spine, 0x80, 0x82)
    m.recolour(spine & (abs(m.y) > 1.0), 0x81, [5])
    for x in (-5.0, -3.0, -1.0, 1.0):
        m.recolour(spine & (m.x > x) & (m.x < x + 0.5), 0x83)
    m.put(m.box(-6.0, 4.0, 1.4, 2.0, 8.5, 9.5, both=True), 0x83, 0x84)            # Pipes along it.
    m.put(m.box(4.0, 9.5, -3.5, 3.5, 7.0, 10.0, corner=2, edge=1.1), 0x81, 0x83)
    m.put(m.box(4.5, 8.5, -2.5, 2.5, 10.0, 11.0, corner=1.6, edge=0.6), 0x80, 0x82)
    m.recolour(m.box(7.0, 9.6, -3.5, 3.5, 8.0, 9.6) & (m.x + abs(m.y) * 0.5 > 7.5), 0x7D, [1, 2, 3])
    m.put(m.box(7.0, 9.0, -2.0, 2.0, 9.0, 10.5, corner=1.1, edge=0.6), 0x0B, 0x7D)
    m.recolour(m.box(7.0, 9.0, -0.25, 0.3, 9.0, 10.5), 0x81)
    m.put(m.box(5.0, 7.0, -1.0, 1.0, 6.0, 7.0), 0x84)
    # Two struts to each engine, that breathes in in front and out behind.
    for a, b in ((0.5, 1.5), (2.5, 3.5)):
        m.put(m.box(a, b, 1.0, 6.5, 9.0, 10.0, both=True), 0x80, 0x83)
    engine = m.box(-0.5, 4.5, 6.0, 10.0, 7.5, 11.0, edge=1.1, both=True) & (np.minimum(abs(m.y) - 6, 10 - abs(m.y)) + m.z - 7.5 > 1.1)
    m.put(engine, 0x91, 0x93)
    m.recolour(engine & (abs(abs(m.y) - 8) < 1), 0x90, [5])
    for x in (-0.5, 3.5):
        m.recolour(engine & (m.x > x) & (m.x < x + 1), 0x82)
    m.recolour(engine & (m.z > 8.0) & (m.z < 10.5) & (abs(abs(m.y) - 8) < 1.5), 0x86, [0, 1])
    # Claws that hold the load.
    for x in (-4.0, 0.0):
        m.put(m.box(x, x + 1, 1.5, 3.5, 7.5, 8.5, both=True), 0x83)
        m.put(m.box(x, x + 1, 3.0, 3.5, 5.5, 8.0, both=True), 0x84)
    # The tail: two fins going out and back, and standing up.
    y = abs(m.y)
    m.put(m.box(-8.0, -5.0, -2.5, 2.5, 8.0, 10.0, corner=1.1, edge=0.6), 0x82, 0x83)
    fin = (y > 1.5) & (y < 7.0) & (m.x + y * 0.75 < -2.5) & (m.x + y * 0.75 > -5.2) & (m.x > -9.0)
    m.put(fin & (m.z > 8.5) & (m.z < 9.5 + np.floor(y - 1.5) * 0.5) & (m.z > 8.5 + np.floor(y - 1.5) * 0.25), 0x91, 0x92)
    m.recolour(fin & (y > 5.5), 0x80)
    m.recolour(fin & (y < 3.0), 0x82)
    m.put(m.box(-9.0, -7.5, 0.5, 1.5, 8.5, 9.5, both=True), 0x83)
    m.recolour(m.box(-9.0, -8.5, 0.5, 1.5, 8.5, 9.5, both=True), BLACK, [0])
    return m.cells()


def ornithopter(cube, beat):
    """beat: 0 wings up, 1 spread, 2 down and drawn back."""
    m = Model(cube, 14, 0, 16)
    y = abs(m.y)
    white, pale = 0x0F, 0x7E
    m.put(m.box(-1.5, 5.5, -2.0, 2.0, 7.5, 10.5, corner=1.6, edge=1.1), pale, 0x81)
    m.put(m.box(-3.5, 0.0, -1.5, 1.5, 8.0, 10.0, corner=1.1, edge=0.6), 0x81, 0x82)
    m.recolour(m.box(-1.0, 4.0, -0.5, 0.5, 10.0, 10.5), 0x82, [5])
    m.put(m.box(3.5, 7.0, -1.0, 1.0, 8.0, 10.0, edge=0.6), 0x0B, 0x7D)           # The canopy, and its glint.
    m.recolour(m.box(5.0, 6.0, -0.5, 0.5, 9.0, 10.0), 0x0A, [5])
    m.put(m.box(6.5, 8.0, -0.5, 0.5, 8.0, 9.0), 0x82)
    m.put(m.box(3.0, 7.0, 2.5, 3.5, 7.5, 8.5, both=True), 0x82, 0x83)             # Guns.
    m.put(m.box(2.0, 4.0, 1.5, 3.5, 8.0, 9.0, both=True), 0x81, 0x83)
    m.recolour(m.box(6.5, 7.0, 2.5, 3.5, 7.5, 8.5, both=True), BLACK, [1])
    # A thin tail with fins, one of them upright.
    m.put(m.box(-8.0, -3.0, -0.5, 0.5, 8.5, 9.5), white, 0x81)
    m.put((m.x > -7.5) & (m.x < -4.0) & (y < 2.5) & (m.x + y < -4.5) & (m.x + y > -7.5) & (m.z > 8.5) & (m.z < 9.0), pale, 0x81)
    m.put((m.x > -8.0) & (abs(m.y) < 0.5) & (m.z > 9.0) & (m.z < 12.0) & (m.x < -5.0) & (m.x + m.z < 4.5) & (m.x + m.z > 1.6), white, 0x81)
    m.put(m.box(-1.0, 0.0, 1.5, 2.0, 6.5, 8.0, both=True), 0x84)                  # Feet, folded.
    m.put(m.box(-1.0, 1.5, 1.5, 2.0, 6.0, 6.5, both=True), 0x84)
    # The wings.
    span, slope, back = ((8.5, 0.5, 0.0), (11.5, 0.0, 0.0), (6.5, -0.5, 0.6))[beat]
    z = 9.5 + np.floor((y - 1.5) / 1.0) * slope
    lead, trail = 4.0 - (y - 1.5) * (back + 0.06), 0.8 - (y - 1.5) * (back - 0.12)
    wing = (y > 1.5) & (y < span) & (m.x < lead) & (m.x > trail) & (m.z > z) & (m.z < z + 0.5)
    m.put(wing, white, 0x81)
    m.recolour(wing & (m.x < trail + 0.7), 0x81, [5])
    m.recolour(wing & (m.x > lead - 0.6), pale, [5])
    m.recolour(wing & (y > span * 0.62) & (y < span * 0.62 + 2.0), 0x91)
    m.recolour(wing & (y > span - 0.5), 0x81)
    # Where they are hinged.
    m.put(m.box(0.5, 3.5, 1.0, 2.5, 9.0, 11.0, edge=0.6, both=True), 0x82, 0x83)
    return m.cells()


def frigate(cube):
    m = Model(cube, 18, 0, 18)
    white, pale = 0x0F, 0x7E
    hull = lambda a, b, r=0.0: ((m.x > a) & (m.x < b) & (abs(m.y) < 7.0 - r) & (abs(m.z - FLY) < 5.0 - r)
                                & (abs(m.y) + abs(m.z - FLY) < 8.6 - r * 1.4))
    m.put(hull(-11.5, 8.0), 0x81, 0x83)
    m.recolour(hull(-11.5, 8.0) & (abs(m.y) < 3.5), pale, [5])
    m.recolour(hull(-11.5, 8.0) & (abs(m.y) < 2.0), white, [5])
    for x in (6.5, 2.5, -1.5, -5.5, -9.5):                                       # Ribs, with a groove on each side.
        m.cut(((m.x > x) & (m.x < x + 1.5)) & ~hull(-20, 20, 0.5))
        m.recolour((m.x > x) & (m.x < x + 1.5), 0x84)
        m.recolour((m.x > x + 0.5) & (m.x < x + 1.0), 0x83)
    for a in (4.0, 0.0, -4.0, -8.0):                                             # Windows and panels between them.
        m.recolour((m.x > a) & (m.x < a + 2.5) & (abs(m.z - FLY) < 0.6) & (np.floor(m.x / 0.5) % 2 == 0), 0xA7, [2, 3])
        m.put(m.box(a + 0.5, a + 2.0, 1.0, 2.5, FLY + 4.5, FLY + 5.5, both=True), 0x82, 0x83)
    # The nose: white, slanting to the front, with its red windows.
    nose = (m.x > 8.0) & (m.x < 12.0) & (abs(m.y) < 7.0) & (abs(m.z - FLY) < 5.0) & (abs(m.y) + abs(m.z - FLY) + (m.x - 8.0) < 8.6) & (m.x + abs(m.y) * 0.6 < 13.6)
    m.put(nose, white, white)
    m.recolour(nose & (m.x < 8.5), 0x82)
    m.recolour(nose & (m.x > 10.0) & (m.x < 11.5) & (abs(m.y) > 0.5) & (abs(m.y) < 2.5) & (m.z > FLY + 1), 0x32)
    # Landing pods at the corners.
    for a, b in ((4.0, 8.0), (-12.0, -8.0)):
        m.put(m.box(a + 1.0, b - 1.0, 6.0, 8.0, FLY - 2.5, FLY + 0.5, both=True), 0x84)
        pod = m.box(a, b, 7.5, 10.5, FLY - 4.0, FLY + 1.5, corner=1.1, edge=1.1, both=True)
        m.put(pod, 0x80, 0x82)
        m.recolour(pod & (m.x < a + 1), 0x83)
        m.recolour(pod & (m.z < FLY - 2.5), 0x84)
    # Behind: four engines.
    m.put(hull(-12.5, -11.5, 1.5), 0x84)
    for q in (-2.5, 2.5):
        for side in (-1, 1):
            c, d = abs(m.y * side - 2.5), abs(m.z - FLY - q * 0.8)
            jet = (np.maximum(np.maximum(c, d), (c + d) / 1.42) < 1.8) & (m.x > -14.0) & (m.x < -12.0)
            m.put(jet, 0x82, 0x83)
            m.recolour(jet & (np.maximum(c, d) < 1.1), BLACK, [0])
    return m.cells()


# How high the middle of the sprites of vehicles is.
MIDDLE = {"siege_tank": 0, "devastator": 1, "harvester": 1.5}
AIRCRAFT = ("carryall", "ornithopter", "frigate")

# The pictures of each: the frames, and at the end what turns by itself.
MODELS = {
    "siege_tank": [[siege_body], [siege_turret]], "tank": [[tank_body], [tank_turret]],
    "launcher": [[tank_body], [launcher_turret]], "deviator": [[tank_body], [launcher_turret]],
    "sonic_tank": [[tank_body], [sonic_turret]], "devastator": [[devastator_body], [devastator_turret]],
    "trike": [[trike]], "raider_trike": [[trike]], "quad": [[quad]], "harvester": [[harvester]], "mcv": [[mcv]],
    "carryall": [[carryall], [lambda c: carryall(c, True)]],
    "ornithopter": [[lambda c, b=b: ornithopter(c, b)] for b in range(3)],
    "frigate": [[frigate]],
}

data, out, *only = sys.argv[1:]
os.makedirs(out, exist_ok=True)
_, palette = dune2.sprites(data)
for unit in only or MODELS:
    pictures = [[part(CUBE) for part in picture] for picture in MODELS[unit]]
    flies = unit in AIRCRAFT
    told = {"slope": SLOPE, "centre": FLY * math.cos(math.radians(SLOPE)) if flies else MIDDLE.get(unit, 0.5),
            "turret": len(pictures) > 1 and not flies, "cube": CUBE, "pictures": pictures, "palette": palette.tolist()}
    with open("%s/%s.cells.json" % (out, unit), "w") as f:
        json.dump(told, f)
