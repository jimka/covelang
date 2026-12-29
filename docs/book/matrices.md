# Matrices

How do you turn a picture? This program draws an arrow, gives it a quarter turn to the left, and then another:

```cove
// turn.cove
import std::io;
import std::slice { Slice };
import std::types { size_t };

typedef float<2> Point;    // x to the right, y upwards
typedef float<2,2> Matrix;

// Whether one of the points, moved by the matrix, is at this place.
bool is_drawn(Slice<const Point> points, Matrix matrix, Point place) {
    for (size_t i = 0; i < points.len; i++) {
        if (matrix * points[i] == place) {
            return true;
        }
    }

    return false;
}

// Draws points, moved by a matrix. The middle of the picture is 0, 0.
void draw(Slice<const Point> points, Matrix matrix) {
    for (int y = 2; y >= -2; y--) {
        for (int x = -2; x <= 2; x++) {
            Point place = { (float)x, (float)y };
            io::write(is_drawn(points, matrix, place) ? " #" : " .");
        }

        io::write_line("");
    }
}

int main() {
    Point arrow[] = {
        { -2, 0 }, { -1, 0 }, { 0, 0 }, { 1, 0 }, { 2, 0 }, { 1, 1 }, { 1, -1 }
    };
    Matrix same = { { 1, 0 }, { 0, 1 } };
    Matrix left = { { 0, 1 }, { -1, 0 } };

    draw(arrow, same);
    io::write_line("Turned left:");
    draw(arrow, left);
    io::write_line("Turned left twice:");
    draw(arrow, left * left);

    return 0;
}
```

```console
$ cove run turn.cove
 . . . . .
 . . . # .
 # # # # #
 . . . # .
 . . . . .
Turned left:
 . . # . .
 . # # # .
 . . # . .
 . . # . .
 . . # . .
Turned left twice:
 . . . . .
 . # . . .
 # # # # #
 . # . . .
 . . . . .
```

The arrow is seven points. Each is a vector with two lanes: how far to the right, and how far up. The middle of the picture is `{ 0, 0 }`, and a number below zero means to the left, or down.

## Reading a matrix

A **matrix** says where points go. `float<2,2>` holds two vectors, its **columns**, each in its own braces. The first 2 is how many, and the second how long each is.

| | `{ 1, 0 }`, one step right, goes to | `{ 0, 1 }`, one step up, goes to |
| --- | --- | --- |
| `same` | `{ 1, 0 }` | `{ 0, 1 }` |
| `left` | `{ 0, 1 }`, up | `{ -1, 0 }`, left |

The first column is where a step to the right goes, and the second is where a step up goes. `same` leaves both as they are. In `left`, right becomes up, and up becomes left. That is the quarter turn.

## Moving a point

`matrix * point` gives the point's new place. The two columns are enough for that, as every point is so many steps right and so many up. `{ 1, 1 }` is one of each. So `left` moves it to `{ 0, 1 } + { -1, 0 }`, which is `{ -1, 1 }`.

Write the matrix first. `point * matrix` is allowed too, but here it would turn the other way.

## Two moves in one

`left * left` is one matrix that turns twice. However many moves you join, each point is then moved only once.

The order matters. In `a * b`, the points are moved by `b` first, and then by `a`.

## Comparing places

`is_drawn` compares places with `==`. That is safe here, as all the numbers are whole. After a turn by another angle, they would be rounded, and nearly equal isn't equal.

## Larger ones

Games and 3D pictures use `float<4,4>`. `std::math` makes such matrices for you: to turn, to move, or to look through a camera.

## Exercises

1. Write a matrix that mirrors the arrow, so that it points to the left, while up stays up.
2. Multiply that matrix with `left`, in both orders, and draw both results.

[std::math](../std/math.md) lists the functions, and [Matrix types](../spec/7-17-matrix-types.md) has the exact rules.

Next: [The release build](the-release-build.md)
