#pragma once

// Points and 2D affine matrices in PDF's convention, ISO 32000-1 §8.3.3: [a b c d e f] maps
// (x, y) to (a*x + c*y + e, b*x + d*y + f).

struct Point
{
    double x = 0.0;
    double y = 0.0;
};

struct Matrix
{
    double a = 1.0;
    double b = 0.0;
    double c = 0.0;
    double d = 1.0;
    double e = 0.0;
    double f = 0.0;
};

// The matrix that applies first, then second.
Matrix matrix_multiply(const Matrix& first, const Matrix& second);

Point matrix_apply(const Matrix& m, Point p);

// Inverse of m. Returns false if m can't be inverted.
bool matrix_invert(const Matrix& m, Matrix& out);

// Average scale factor: how much m stretches lengths (square root of the determinant).
double matrix_scale(const Matrix& m);

// Smallest scale factor of m in any direction (its smaller singular value).
double matrix_min_scale(const Matrix& m);

// True if m scales equally in every direction (rotation and uniform scale, maybe a flip).
bool matrix_is_uniform(const Matrix& m);

Matrix matrix_translate(double x, double y);
Matrix matrix_scaling(double x, double y);
