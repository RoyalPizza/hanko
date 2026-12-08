#include "render/geometry.hpp"

#include <cmath>

constexpr double SINGULAR_LIMIT = 1e-12;
constexpr double UNIFORM_TOLERANCE = 0.01;

Matrix matrix_multiply(const Matrix& first, const Matrix& second)
{
    Matrix m;
    m.a = first.a * second.a + first.b * second.c;
    m.b = first.a * second.b + first.b * second.d;
    m.c = first.c * second.a + first.d * second.c;
    m.d = first.c * second.b + first.d * second.d;
    m.e = first.e * second.a + first.f * second.c + second.e;
    m.f = first.e * second.b + first.f * second.d + second.f;
    return m;
}

Point matrix_apply(const Matrix& m, Point p)
{
    Point out;
    out.x = m.a * p.x + m.c * p.y + m.e;
    out.y = m.b * p.x + m.d * p.y + m.f;
    return out;
}

bool matrix_invert(const Matrix& m, Matrix& out)
{
    double det = m.a * m.d - m.b * m.c;
    if (std::fabs(det) < SINGULAR_LIMIT)
    {
        return false;
    }

    out.a = m.d / det;
    out.b = -m.b / det;
    out.c = -m.c / det;
    out.d = m.a / det;
    out.e = (m.c * m.f - m.d * m.e) / det;
    out.f = (m.b * m.e - m.a * m.f) / det;
    return true;
}

double matrix_scale(const Matrix& m)
{
    return std::sqrt(std::fabs(m.a * m.d - m.b * m.c));
}

double matrix_min_scale(const Matrix& m)
{
    // Singular values of [a b; c d]: sqrt((s - sqrt(s^2 - 4 det^2)) / 2) for the smaller one,
    // where s is the sum of the squared entries.
    double sum = m.a * m.a + m.b * m.b + m.c * m.c + m.d * m.d;
    double det = m.a * m.d - m.b * m.c;
    double root = std::sqrt(std::fmax(0.0, sum * sum - 4.0 * det * det));
    return std::sqrt(std::fmax(0.0, (sum - root) / 2.0));
}

bool matrix_is_uniform(const Matrix& m)
{
    // Columns must be equally long and perpendicular.
    double len_x = std::sqrt(m.a * m.a + m.b * m.b);
    double len_y = std::sqrt(m.c * m.c + m.d * m.d);
    if (len_x < SINGULAR_LIMIT || len_y < SINGULAR_LIMIT)
    {
        return false;
    }

    double dot = (m.a * m.c + m.b * m.d) / (len_x * len_y);
    return std::fabs(len_x - len_y) <= UNIFORM_TOLERANCE * len_x &&
           std::fabs(dot) <= UNIFORM_TOLERANCE;
}

Matrix matrix_translate(double x, double y)
{
    Matrix m;
    m.e = x;
    m.f = y;
    return m;
}

Matrix matrix_scaling(double x, double y)
{
    Matrix m;
    m.a = x;
    m.d = y;
    return m;
}
