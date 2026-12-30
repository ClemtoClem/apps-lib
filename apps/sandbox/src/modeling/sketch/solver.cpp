// Définitions de modeling/sketch/sketch.hpp : solveur de contraintes 2D.
#include "sandbox/modeling/sketch/sketch.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

namespace modeling::sketch {

double Vec2d::Length() const noexcept { return std::sqrt(LengthSq()); }

PointId Sketch::AddPoint(Vec2d p, bool fixed) {
	const PointId id = static_cast<PointId>(points.size());
	points.push_back(SketchPoint{id, p, fixed});
	return id;
}

CurveId Sketch::AddLine(PointId a, PointId b, bool construction) {
	const CurveId id = static_cast<CurveId>(curves.size());
	curves.push_back(Curve{id, CurveKind::Line, a, b, kInvalidId, construction});
	return id;
}

CurveId Sketch::AddCircle(PointId center, PointId rim, bool construction) {
	const CurveId id = static_cast<CurveId>(curves.size());
	curves.push_back(Curve{id, CurveKind::Circle, center, rim, kInvalidId, construction});
	return id;
}

CurveId Sketch::AddArc(PointId center, PointId start, PointId end, bool construction) {
	const CurveId id = static_cast<CurveId>(curves.size());
	curves.push_back(Curve{id, CurveKind::Arc, center, start, end, construction});
	return id;
}

ConstraintId Sketch::AddConstraint(Constraint constraint) {
	const ConstraintId id = static_cast<ConstraintId>(constraints.size());
	constraint.id = id;
	constraints.push_back(std::move(constraint));
	return id;
}

Option<String> SyncDrivingValues(Sketch &sketch, const parametric::ParameterTable &parameters) {
	for (Constraint &constraint : sketch.constraints) {
		if (constraint.parameter == parametric::kNoParameter)
			continue;
		const Option<Quantity> value = parameters.Get(constraint.parameter);
		if (!value)
			return Some(sandbox::Phrase("sandbox.msg.constraint.parameter.not.found", constraint.id));
		const bool wantsAngle = constraint.kind == ConstraintKind::Angle;
		const bool wantsLength = constraint.kind == ConstraintKind::Distance ||
								 constraint.kind == ConstraintKind::Radius ||
								 constraint.kind == ConstraintKind::Diameter;
		if (!wantsAngle && !wantsLength)
			return Some(sandbox::Phrase("sandbox.msg.constraint.not.a.driving.dimension", constraint.id));
		const MeasureKind expected = wantsAngle ? MeasureKind::Angle : MeasureKind::Length;
		if (value->kind != expected)
			return Some(sandbox::Phrase("sandbox.msg.constraint.expected.got", constraint.id,
									   MeasureKindName(expected), MeasureKindName(value->kind)));
		constraint.value = value->si;
	}
	return NONE;
}

namespace {

bool IsLine(const Curve &curve) noexcept { return curve.kind == CurveKind::Line; }
bool IsCircular(const Curve &curve) noexcept {
	return curve.kind == CurveKind::Circle || curve.kind == CurveKind::Arc;
}
double Distance(const Vec2d &a, const Vec2d &b) noexcept { return (b - a).Length(); }

Option<String> Validate(const Sketch &sketch) {
	const size_t pointCount = sketch.points.size();
	const size_t curveCount = sketch.curves.size();
	for (size_t i = 0; i < pointCount; ++i)
		if (sketch.points[i].id != i)
			return Some(sandbox::Phrase("sandbox.msg.vertex.inconsistent.identifier", i));
	for (size_t i = 0; i < curveCount; ++i) {
		const Curve &curve = sketch.curves[i];
		if (curve.id != i)
			return Some(sandbox::Phrase("sandbox.msg.curve.inconsistent.identifier", i));
		const size_t needed = curve.kind == CurveKind::Arc ? 3 : 2;
		const PointId ids[3] = {curve.a, curve.b, curve.c};
		for (size_t k = 0; k < needed; ++k)
			if (ids[k] >= pointCount)
				return Some(sandbox::Phrase("sandbox.msg.curve.vertex.not.found", i, ids[k]));
		if (curve.kind == CurveKind::Line && curve.a == curve.b)
			return Some(sandbox::Phrase("sandbox.msg.curve.zero.length.line", i));
	}
	for (const Constraint &c : sketch.constraints) {
		for (const PointId point : c.points)
			if (point >= pointCount)
				return Some(sandbox::Phrase("sandbox.msg.constraint.vertex.not.found", c.id, point));
		for (const CurveId curve : c.curves)
			if (curve >= curveCount)
				return Some(sandbox::Phrase("sandbox.msg.constraint.curve.not.found", c.id, curve));
		const Curve *first = c.curves.size() > 0 ? &sketch.curves[c.curves[0]] : nullptr;
		const Curve *second = c.curves.size() > 1 ? &sketch.curves[c.curves[1]] : nullptr;
		const auto need = [&](bool condition, std::string_view message) -> Option<String> {
			return condition ? Option<String>(NONE) : Some(sandbox::Phrase("sandbox.msg.constraint", c.id, message));
		};
		switch (c.kind) {
		case ConstraintKind::Coincident:
			if (Option<String> error = need(c.points.size() >= 2, "sandbox.msg.two.vertices.expected")) return error;
			break;
		case ConstraintKind::Horizontal:
		case ConstraintKind::Vertical:
			if (Option<String> error = need(first && IsLine(*first), "sandbox.msg.line.expected")) return error;
			break;
		case ConstraintKind::Parallel:
		case ConstraintKind::Perpendicular:
		case ConstraintKind::Angle:
			if (Option<String> error = need(first && second && IsLine(*first) && IsLine(*second), "sandbox.msg.two.lines.expected"))
				return error;
			break;
		case ConstraintKind::Tangent: {
			const bool mixed = first && second && ((IsLine(*first) && IsCircular(*second)) ||
												   (IsCircular(*first) && IsLine(*second)));
			const bool bothCircular = first && second && IsCircular(*first) && IsCircular(*second);
			if (Option<String> error = need(mixed || bothCircular, "sandbox.msg.line.circle.or.two.circles.expected")) return error;
			break;
		}
		case ConstraintKind::Equal: {
			const bool bothLines = first && second && IsLine(*first) && IsLine(*second);
			const bool bothCircular = first && second && IsCircular(*first) && IsCircular(*second);
			if (Option<String> error = need(bothLines || bothCircular, "sandbox.msg.two.lines.or.two.circles.arcs.expected"))
				return error;
			break;
		}
		case ConstraintKind::PointOnCurve:
			if (Option<String> error = need(c.points.size() >= 1 && first, "sandbox.msg.vertex.and.curve.expected")) return error;
			break;
		case ConstraintKind::Midpoint:
			if (Option<String> error = need(c.points.size() >= 1 && first && IsLine(*first), "sandbox.msg.vertex.and.line.expected"))
				return error;
			break;
		case ConstraintKind::Symmetric:
			if (Option<String> error = need(c.points.size() >= 2 && first && IsLine(*first), "sandbox.msg.two.vertices.and.a.line.expected"))
				return error;
			break;
		case ConstraintKind::Fix:
			if (Option<String> error = need(!c.points.empty(), "sandbox.msg.at.least.one.vertex.expected")) return error;
			break;
		case ConstraintKind::Distance:
			if (Option<String> error = need(c.points.size() >= 2 || (first && IsLine(*first)), "sandbox.msg.two.vertices.or.a.line.expected"))
				return error;
			break;
		case ConstraintKind::Radius:
		case ConstraintKind::Diameter:
			if (Option<String> error = need(first && IsCircular(*first), "sandbox.msg.circle.or.arc.expected")) return error;
			break;
		}
	}
	return NONE;
}

void AppendResiduals(const Sketch &sketch, std::span<const double> x, std::vector<double> &out) {
	const auto P = [&](PointId id) noexcept {
		const size_t index = 2 * static_cast<size_t>(id);
		return Vec2d{x[index], x[index + 1]};
	};
	const auto Direction = [&](const Curve &curve) noexcept { return P(curve.b) - P(curve.a); };
	const auto Radius = [&](const Curve &curve) noexcept { return Distance(P(curve.a), P(curve.b)); };
	const auto SafeLength = [](const Vec2d &v) noexcept { return std::max(v.Length(), 1e-12); };
	out.clear();
	for (const Constraint &c : sketch.constraints) {
		if (!c.driving || c.kind == ConstraintKind::Fix)
			continue;
		const Curve *first = c.curves.size() > 0 ? &sketch.curves[c.curves[0]] : nullptr;
		const Curve *second = c.curves.size() > 1 ? &sketch.curves[c.curves[1]] : nullptr;
		switch (c.kind) {
		case ConstraintKind::Coincident: {
			const Vec2d d = P(c.points[0]) - P(c.points[1]);
			out.push_back(d.x);
			out.push_back(d.y);
			break;
		}
		case ConstraintKind::Horizontal: {
			const Vec2d d = Direction(*first);
			out.push_back(d.y);
			break;
		}
		case ConstraintKind::Vertical: {
			const Vec2d d = Direction(*first);
			out.push_back(d.x);
			break;
		}
		case ConstraintKind::Parallel: {
			const Vec2d u = Direction(*first), v = Direction(*second);
			out.push_back(u.Cross(v) / std::max(SafeLength(u), SafeLength(v)));
			break;
		}
		case ConstraintKind::Perpendicular: {
			const Vec2d u = Direction(*first), v = Direction(*second);
			out.push_back(u.Dot(v) / std::max(SafeLength(u), SafeLength(v)));
			break;
		}
		case ConstraintKind::Tangent: {
			const Curve *line = IsLine(*first) ? first : (IsLine(*second) ? second : nullptr);
			if (line) {
				const Curve *circle = line == first ? second : first;
				const Vec2d a = P(line->a), d = P(line->b) - a;
				const Vec2d center = P(circle->a);
				const double distance = std::fabs(d.Cross(center - a)) / SafeLength(d);
				out.push_back(distance - Radius(*circle));
			} else {
				const double r1 = Radius(*first), r2 = Radius(*second);
				const double target = c.tangentInternal ? std::fabs(r1 - r2) : r1 + r2;
				out.push_back(Distance(P(first->a), P(second->a)) - target);
			}
			break;
		}
		case ConstraintKind::Equal: {
			if (IsLine(*first))
				out.push_back(Direction(*first).Length() - Direction(*second).Length());
			else
				out.push_back(Radius(*first) - Radius(*second));
			break;
		}
		case ConstraintKind::PointOnCurve: {
			const Vec2d p = P(c.points[0]);
			if (IsLine(*first)) {
				const Vec2d a = P(first->a), d = P(first->b) - a;
				out.push_back(d.Cross(p - a) / SafeLength(d));
			} else {
				out.push_back(Distance(p, P(first->a)) - Radius(*first));
			}
			break;
		}
		case ConstraintKind::Midpoint: {
			const Vec2d middle = (P(first->a) + P(first->b)) * 0.5;
			const Vec2d d = P(c.points[0]) - middle;
			out.push_back(d.x);
			out.push_back(d.y);
			break;
		}
		case ConstraintKind::Symmetric: {
			const Vec2d a = P(first->a), d = P(first->b) - a;
			const Vec2d p0 = P(c.points[0]), p1 = P(c.points[1]);
			const Vec2d middle = (p0 + p1) * 0.5;
			const double length = SafeLength(d);
			out.push_back(d.Cross(middle - a) / length); // milieu sur l'axe
			out.push_back((p1 - p0).Dot(d) / length);   // segment perpendiculaire à l'axe
			break;
		}
		case ConstraintKind::Fix:
			break;
		case ConstraintKind::Distance: {
			if (c.points.size() >= 2)
				out.push_back(Distance(P(c.points[0]), P(c.points[1])) - c.value);
			else
				out.push_back(Direction(*first).Length() - c.value);
			break;
		}
		case ConstraintKind::Radius:
			out.push_back(Radius(*first) - c.value);
			break;
		case ConstraintKind::Diameter:
			out.push_back(2.0 * Radius(*first) - c.value);
			break;
		case ConstraintKind::Angle: {
			const Vec2d u = Direction(*first), v = Direction(*second);
			const double angle = std::atan2(u.Cross(v), u.Dot(v));
			out.push_back(std::remainder(angle - c.value, 2.0 * std::numbers::pi));
			break;
		}
		}
	}
	// Invariant intrinsèque d'un arc : le centre est équidistant du début et de la fin.
	for (const Curve &curve : sketch.curves)
		if (curve.kind == CurveKind::Arc) {
			const Vec2d center = P(curve.a);
			out.push_back(Distance(center, P(curve.b)) - Distance(center, P(curve.c)));
		}
}

/// Résolution d'un système linéaire dense par élimination de Gauss avec pivot partiel.
bool SolveDense(std::vector<double> &a, size_t n, std::vector<double> &b) {
	for (size_t col = 0; col < n; ++col) {
		size_t pivot = col;
		double best = std::fabs(a[col * n + col]);
		for (size_t row = col + 1; row < n; ++row) {
			const double candidate = std::fabs(a[row * n + col]);
			if (candidate > best) {
				best = candidate;
				pivot = row;
			}
		}
		if (best < 1e-18)
			return false;
		if (pivot != col) {
			for (size_t k = col; k < n; ++k)
				std::swap(a[col * n + k], a[pivot * n + k]);
			std::swap(b[col], b[pivot]);
		}
		const double diagonal = a[col * n + col];
		for (size_t row = col + 1; row < n; ++row) {
			const double factor = a[row * n + col] / diagonal;
			if (factor == 0.0)
				continue;
			a[row * n + col] = 0.0;
			for (size_t k = col + 1; k < n; ++k)
				a[row * n + k] -= factor * a[col * n + k];
			b[row] -= factor * b[col];
		}
	}
	for (size_t i = n; i-- > 0;) {
		double sum = b[i];
		for (size_t k = i + 1; k < n; ++k)
			sum -= a[i * n + k] * b[k];
		b[i] = sum / a[i * n + i];
	}
	return true;
}

/// Rang d'une matrice dense (rows × cols, ligne-majore) par élimination avec pivot partiel.
int MatrixRank(std::vector<double> a, size_t rows, size_t cols, double epsilon) {
	if (rows == 0 || cols == 0)
		return 0;
	size_t rank = 0;
	for (size_t col = 0; col < cols && rank < rows; ++col) {
		size_t pivot = rank;
		double best = std::fabs(a[rank * cols + col]);
		for (size_t row = rank + 1; row < rows; ++row) {
			const double candidate = std::fabs(a[row * cols + col]);
			if (candidate > best) {
				best = candidate;
				pivot = row;
			}
		}
		if (best <= epsilon)
			continue;
		if (pivot != rank)
			for (size_t k = col; k < cols; ++k)
				std::swap(a[rank * cols + k], a[pivot * cols + k]);
		const double diagonal = a[rank * cols + col];
		for (size_t row = rank + 1; row < rows; ++row) {
			const double factor = a[row * cols + col] / diagonal;
			if (factor == 0.0)
				continue;
			for (size_t k = col; k < cols; ++k)
				a[row * cols + k] -= factor * a[rank * cols + k];
		}
		++rank;
	}
	return static_cast<int>(rank);
}

} // namespace

SolveReport SketchSolver::Solve(Sketch &sketch, std::span<const PointId> held) const {
	const size_t pointCount = sketch.points.size();
	for (const PointId point : held)
		if (point >= pointCount)
			return SolveReport{false, 0, 0.0, false, 0, sandbox::Phrase("sandbox.msg.vertex.not.found", point)};
	if (Option<String> error = Validate(sketch))
		return SolveReport{false, 0, 0.0, false, 0, error.Unwrap()};

	std::vector<uint8_t> frozen(pointCount, 0);
	for (size_t i = 0; i < pointCount; ++i)
		if (sketch.points[i].fixed)
			frozen[i] = 1;
	for (const PointId point : held)
		frozen[point] = 1;
	for (const Constraint &constraint : sketch.constraints)
		if (constraint.kind == ConstraintKind::Fix)
			for (const PointId point : constraint.points)
				frozen[point] = 1;

	std::vector<double> x(2 * pointCount);
	std::vector<size_t> free;
	for (size_t i = 0; i < pointCount; ++i) {
		x[2 * i] = sketch.points[i].p.x;
		x[2 * i + 1] = sketch.points[i].p.y;
		if (frozen[i] == 0) {
			free.push_back(2 * i);
			free.push_back(2 * i + 1);
		}
	}

	std::vector<double> residuals;
	AppendResiduals(sketch, x, residuals);
	const size_t rows = residuals.size();
	if (rows == 0)
		return SolveReport{true, static_cast<int>(free.size()), 0.0, false, 0, {}};

	const auto cost = [](std::span<const double> values) {
		double total = 0.0;
		for (const double value : values)
			total += value * value;
		return total;
	};
	double energy = cost(residuals);
	if (free.empty()) {
		const double rms = std::sqrt(energy / static_cast<double>(rows));
		if (rms > m_tolerance)
			return SolveReport{false, 0, rms, true, 0, sandbox::Phrase("sandbox.msg.incompatible.constraints.the.last.change.is")};
		return SolveReport{true, 0, rms, false, 0, {}};
	}

	const auto jacobian = [&](const std::vector<double> &at) {
		const size_t columns = free.size();
		std::vector<double> jacobianMatrix(rows * columns);
		std::vector<double> plus, minus;
		const double h = 1e-7; // 0,1 µm : au-dessus du bruit flottant, très sous les tolérances utiles
		for (size_t column = 0; column < columns; ++column) {
			std::vector<double> probe = at;
			probe[free[column]] += h;
			AppendResiduals(sketch, probe, plus);
			probe[free[column]] -= 2.0 * h;
			AppendResiduals(sketch, probe, minus);
			for (size_t row = 0; row < rows; ++row)
				jacobianMatrix[row * columns + column] = (plus[row] - minus[row]) / (2.0 * h);
		}
		return jacobianMatrix;
	};

	double lambda = 1e-6;
	for (int iteration = 0; iteration < 100 && energy > m_tolerance * m_tolerance; ++iteration) {
		const std::vector<double> J = jacobian(x);
		const size_t columns = free.size();
		std::vector<double> normal(columns * columns, 0.0), rhs(columns, 0.0);
		for (size_t row = 0; row < rows; ++row)
			for (size_t c = 0; c < columns; ++c) {
				rhs[c] -= J[row * columns + c] * residuals[row];
				for (size_t d = 0; d < columns; ++d)
					normal[c * columns + d] += J[row * columns + c] * J[row * columns + d];
			}
		for (size_t c = 0; c < columns; ++c)
			normal[c * columns + c] += lambda * std::max(normal[c * columns + c], 1e-12);
		std::vector<double> step = rhs;
		if (!SolveDense(normal, columns, step)) {
			lambda = std::min(lambda * 10.0, 1e12);
			continue;
		}
		std::vector<double> trial = x, trialResiduals;
		for (size_t c = 0; c < columns; ++c)
			trial[free[c]] += step[c];
		AppendResiduals(sketch, trial, trialResiduals);
		const double next = cost(trialResiduals);
		if (next < energy) {
			x = std::move(trial);
			residuals = std::move(trialResiduals);
			energy = next;
			lambda = std::max(lambda * 0.3, 1e-12);
		} else {
			lambda = std::min(lambda * 10.0, 1e12);
			if (lambda >= 1e12)
				break;
		}
	}

	const double rms = std::sqrt(energy / static_cast<double>(rows));
	if (rms > m_tolerance)
		return SolveReport{false, 0, rms, true, 0, sandbox::Phrase("sandbox.msg.incompatible.constraints.the.last.change.is")};

	// Ici seulement on réécrit l'esquisse : en cas d'échec, l'appelant garde l'état précédent.
	for (size_t i = 0; i < pointCount; ++i)
		sketch.points[i].p = Vec2d{x[2 * i], x[2 * i + 1]};

	const std::vector<double> J = jacobian(x);
	const int rank = MatrixRank(J, rows, free.size(), 1e-8);
	const int dof = static_cast<int>(free.size()) - rank;
	const int redundant = std::max(0, static_cast<int>(rows) - rank);
	return SolveReport{true, dof, rms, false, redundant, {}};
}

} // namespace modeling::sketch
