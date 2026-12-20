.pragma library

// The clip rule, once, for every layer and every count.
//
// Bounds overlap, not centre-in-view: a body is drawn in a view when its
// drawn extent — the square of half-width `extent` around its centre —
// intersects the view. A body straddling the seam of two half-open views is
// therefore drawn on both sides, each Canvas clipping its own half.
//
// `x` and `y` are the body's centre in the view's local coordinates (World
// position minus the view's World offset); `w` and `h` are the view's size,
// so the view is the half-open rectangle [0, w) x [0, h). Touching the
// edge is not intersecting it: the right and bottom edges belong to the
// neighbouring view.

function draws(x, y, extent, w, h) {
    return x + extent > 0 && y + extent > 0 && x - extent < w && y - extent < h
}
