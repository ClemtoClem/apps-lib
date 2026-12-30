// Définitions de editor/sketch_controller.hpp
#include "sandbox/editor/sketch_controller.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>

namespace sandbox {

using modeling::FormatQuantity;
using modeling::MeasureKind;
using modeling::Quantity;
using modeling::UnitSettings;
using modeling::parametric::ParameterId;
using modeling::parametric::kNoParameter;
using modeling::sketch::Constraint;
using modeling::sketch::ConstraintId;
using modeling::sketch::ConstraintKind;
using modeling::sketch::Curve;
using modeling::sketch::CurveId;
using modeling::sketch::CurveKind;
using modeling::sketch::FindProfiles;
using modeling::sketch::PlaneFrame;
using modeling::sketch::PointId;
using modeling::sketch::ProfileSet;
using modeling::sketch::SketchPoint;
using modeling::sketch::SketchSolver;
using modeling::sketch::SolveReport;
using modeling::sketch::SyncDrivingValues;
using modeling::sketch::Vec2d;
using modeling::sketch::Vec3d;

const char *SketchToolName(SketchToolKind kind) noexcept {
	switch (kind) {
	case SketchToolKind::Select: return "sandbox.sketch.select";
	case SketchToolKind::Line: return "sandbox.sketch.line";
	case SketchToolKind::Rectangle: return "sandbox.sketch.rectangle";
	case SketchToolKind::Circle: return "sandbox.sketch.circle";
	}
	return "";
}

namespace {

// Radicaux des paramètres créés (`largeur_1`) : des identificateurs, utilisables dans les expressions.
String WidthName() { return DefaultName("sandbox.param.width", "largeur"); }
String HeightName() { return DefaultName("sandbox.param.height", "hauteur"); }
String RadiusName() { return DefaultName("sandbox.param.radius", "rayon"); }
String LengthName() { return DefaultName("sandbox.param.length", "longueur"); }

constexpr double kMinimumLength = 1e-9;
constexpr double kAxisInferenceRad = 3.0 * std::numbers::pi / 180.0;

Vec2d Normalized(const Vec2d &v) { return v.Length() > 1e-15 ? v / v.Length() : Vec2d{1.0, 0.0}; }

void AppendPolyline(const PlaneFrame &plane, const Vec2d &center, double radius, int segments,
					std::vector<std::pair<Vec3d, Vec3d>> &target) {
	if (radius <= 1e-15 || segments < 3)
		return;
	Vec2d previous = center + Vec2d{radius, 0.0};
	for (int i = 1; i <= segments; ++i) {
		const double angle = 2.0 * std::numbers::pi * static_cast<double>(i % segments) / static_cast<double>(segments);
		const Vec2d current = center + Vec2d{std::cos(angle), std::sin(angle)} * radius;
		target.emplace_back(plane.ToWorld(previous), plane.ToWorld(current));
		previous = current;
	}
}

void AppendCircle(const PlaneFrame &plane, const Vec2d &center, const Vec2d &rim, std::vector<std::pair<Vec3d, Vec3d>> &target) {
	AppendPolyline(plane, center, (rim - center).Length(), 48, target);
}

void AppendArc(const PlaneFrame &plane, const Vec2d &center, const Vec2d &start, const Vec2d &end,
			   std::vector<std::pair<Vec3d, Vec3d>> &target) {
	const double radius = (start - center).Length();
	if (radius <= 1e-15)
		return;
	double a0 = std::atan2(start.y - center.y, start.x - center.x);
	double a1 = std::atan2(end.y - center.y, end.x - center.x);
	while (a1 <= a0 + 1e-12)
		a1 += 2.0 * std::numbers::pi;
	const double sweep = std::min(a1 - a0, 2.0 * std::numbers::pi);
	const int segments = std::clamp(static_cast<int>(std::ceil(24.0 * sweep / (2.0 * std::numbers::pi))), 4, 48);
	Vec2d previous = center + Vec2d{std::cos(a0), std::sin(a0)} * radius;
	for (int i = 1; i <= segments; ++i) {
		const double angle = a0 + sweep * static_cast<double>(i) / static_cast<double>(segments);
		const Vec2d current = center + Vec2d{std::cos(angle), std::sin(angle)} * radius;
		target.emplace_back(plane.ToWorld(previous), plane.ToWorld(current));
		previous = current;
	}
}

} // namespace

SketchController::SketchController(PlaneFrame plane, UnitSettings units)
	: m_plane(plane), m_units(units), m_parameters(units) {}

ProfileSet SketchController::Profiles() const { return FindProfiles(m_sketch); }

namespace {

bool PointInLoop(const Vec2d &p, const std::vector<Vec2d> &loop) {
	bool inside = false;
	for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
		const Vec2d &a = loop[i], &b = loop[j];
		if ((a.y > p.y) == (b.y > p.y))
			continue;
		const double x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
		if (p.x < x)
			inside = !inside;
	}
	return inside;
}

bool ProfileContains(const modeling::sketch::Profile &profile, const Vec2d &point) {
	if (!PointInLoop(point, profile.outer.points))
		return false;
	for (const modeling::sketch::ProfileLoop &hole : profile.holes)
		if (PointInLoop(point, hole.points))
			return false;
	return true;
}

} // namespace

Option<size_t> SketchController::ProfileAt(const Vec2d &point) const {
	const ProfileSet set = FindProfiles(m_sketch);
	Option<size_t> best = NONE;
	double bestArea = 0.0;
	for (size_t i = 0; i < set.profiles.size(); ++i) {
		const modeling::sketch::Profile &profile = set.profiles[i];
		if (!ProfileContains(profile, point))
			continue;
		if (!best || profile.area < bestArea) {
			best = Some(i);
			bestArea = profile.area;
		}
	}
	return best;
}

Option<size_t> SketchController::ProfileAtRay(const math::FRay &ray) const {
	const Vec3d origin{static_cast<double>(ray.origin.x), static_cast<double>(ray.origin.y),
					   static_cast<double>(ray.origin.z)};
	const Vec3d direction{static_cast<double>(ray.dir.x), static_cast<double>(ray.dir.y),
						  static_cast<double>(ray.dir.z)};
	const Option<Vec2d> hit = m_plane.IntersectRay(origin, direction);
	if (!hit)
		return NONE;
	return ProfileAt(hit.Unwrap());
}

void SketchController::SetSnapTolerance(double meters) noexcept {
	m_snapTolerance = std::max(meters, 0.0);
}

void SketchController::SetTool(SketchToolKind kind) noexcept {
	m_tool = kind;
	m_anchor = NONE;
	m_hover = HoverState{};
	switch (kind) {
	case SketchToolKind::Select: SetStatus("sandbox.msg.choose.a.sketch.tool.line.rectangle.circle"); break;
	case SketchToolKind::Line: SetStatus("sandbox.msg.click.the.starting.point.of.the.line"); break;
	case SketchToolKind::Rectangle: SetStatus("sandbox.msg.click.the.first.corner.of.the.rectangle.ctrl"); break;
	case SketchToolKind::Circle: SetStatus("sandbox.msg.click.the.centre.of.the.circle"); break;
	}
}

void SketchController::Cancel() noexcept {
	m_anchor = NONE;
	SetStatus("sandbox.msg.sketch.gesture.cancelled");
}

void SketchController::SetStatus(String text, bool error) {
	m_status = std::move(text);
	m_statusError = error;
}

void SketchController::Hover(const math::FRay &ray, bool shift, bool ctrl) {
	const Vec3d origin{static_cast<double>(ray.origin.x), static_cast<double>(ray.origin.y),
					   static_cast<double>(ray.origin.z)};
	const Vec3d direction{static_cast<double>(ray.dir.x), static_cast<double>(ray.dir.y),
						  static_cast<double>(ray.dir.z)};
	const Option<Vec2d> hit = m_plane.IntersectRay(origin, direction);
	if (!hit) {
		m_hover = HoverState{};
		return;
	}
	UpdateHover(hit.Unwrap(), shift, ctrl);
}

SketchController::Snap SketchController::ResolveSnap(const Vec2d &raw) const {
	Snap snap;
	snap.point = raw;
	double best = m_snapTolerance;
	Option<PointId> bestId = NONE;
	for (const SketchPoint &point : m_sketch.points) {
		const double distance = (point.p - raw).Length();
		if (distance <= best) {
			best = distance;
			bestId = Some(point.id);
		}
	}
	if (bestId) {
		snap.existing = bestId;
		snap.point = m_sketch.points[bestId.Unwrap()].p;
		snap.origin = snap.point.Length() <= m_snapTolerance;
		snap.label = snap.origin ? Phrase("sandbox.origin") : Phrase("sandbox.msg.endpoint");
		return snap;
	}
	if (raw.Length() <= m_snapTolerance) {
		snap.point = {0.0, 0.0};
		snap.origin = true;
		snap.label = Phrase("sandbox.origin");
	}
	return snap;
}

void SketchController::UpdateHover(const Vec2d &raw, bool shift, bool ctrl) {
	m_hover = HoverState{};
	m_hover.valid = true;
	m_hover.shift = shift;
	m_hover.ctrl = ctrl;
	const Snap snap = ResolveSnap(raw);
	m_hover.cursor = snap.point;
	m_hover.existing = snap.existing;
	m_hover.origin = snap.origin;
	m_hover.inference = snap.label;

	// Ligne en cours : accrochage d'axe (Maj = axe dominant, sinon quasi-horizontal/vertical).
	if (m_tool == SketchToolKind::Line && m_anchor && snap.existing.IsNone() && !snap.origin) {
		const Vec2d delta = raw - m_anchor->point;
		const double length = delta.Length();
		if (length > 1e-12) {
			const double sinTolerance = std::sin(kAxisInferenceRad);
			const bool nearHorizontal = std::fabs(delta.y) <= length * sinTolerance;
			const bool nearVertical = std::fabs(delta.x) <= length * sinTolerance;
			bool lockHorizontal = false;
			bool lockVertical = false;
			if (shift) {
				if (std::fabs(delta.x) >= std::fabs(delta.y))
					lockHorizontal = true;
				else
					lockVertical = true;
			} else if (nearHorizontal != nearVertical) {
				lockHorizontal = nearHorizontal;
				lockVertical = nearVertical;
			}
			if (lockHorizontal) {
				m_hover.cursor = {raw.x, m_anchor->point.y};
				m_hover.axis = AxisLock::Horizontal;
				m_hover.existing = NONE;
				m_hover.origin = false;
				m_hover.inference = Phrase("sandbox.msg.horizontal");
			} else if (lockVertical) {
				m_hover.cursor = {m_anchor->point.x, raw.y};
				m_hover.axis = AxisLock::Vertical;
				m_hover.existing = NONE;
				m_hover.origin = false;
				m_hover.inference = Phrase("sandbox.msg.vertical");
			}
		}
	}
}

bool SketchController::Click(const math::FRay &ray, bool shift, bool ctrl) {
	Hover(ray, shift, ctrl);
	const modeling::sketch::Sketch sketchBefore = m_sketch;
	const modeling::parametric::ParameterTable parametersBefore = m_parameters;
	const uint32_t indexBefore = m_nextIndex;
	if (CommitClick())
		return true;
	m_sketch = sketchBefore; // un clic qui n'aboutit pas ne laisse aucune géométrie
	m_parameters = parametersBefore;
	m_nextIndex = indexBefore;
	return false;
}

bool SketchController::ClickAt(const Vec2d &point, bool shift, bool ctrl) {
	UpdateHover(point, shift, ctrl);
	const modeling::sketch::Sketch sketchBefore = m_sketch;
	const modeling::parametric::ParameterTable parametersBefore = m_parameters;
	const uint32_t indexBefore = m_nextIndex;
	if (CommitClick())
		return true;
	m_sketch = sketchBefore;
	m_parameters = parametersBefore;
	m_nextIndex = indexBefore;
	return false;
}

bool SketchController::CommitClick() {
	if (!m_hover.valid) {
		SetStatus("sandbox.msg.the.ray.does.not.meet.the.sketch.plane", true);
		return false;
	}
	if (m_tool == SketchToolKind::Select) {
		SetStatus("sandbox.msg.choose.a.sketch.tool", true);
		return false;
	}
	if (!m_anchor) {
		Anchor anchor;
		anchor.point = m_hover.cursor;
		anchor.existing = m_hover.existing;
		anchor.origin = m_hover.origin;
		anchor.fromCenter = m_tool == SketchToolKind::Rectangle && m_hover.ctrl;
		m_anchor = Some(anchor);
		switch (m_tool) {
		case SketchToolKind::Line: SetStatus("sandbox.msg.click.the.end.point.or.type.a.length"); break;
		case SketchToolKind::Rectangle:
			SetStatus(m_hover.ctrl ? "sandbox.msg.click.a.corner.from.the.centre.or.type.width"
								   : "sandbox.msg.click.the.opposite.corner.or.type.width.height");
			break;
		case SketchToolKind::Circle: SetStatus("sandbox.msg.click.a.point.of.the.radius.or.type.a.radius"); break;
		case SketchToolKind::Select: break;
		}
		return false;
	}

	switch (m_tool) {
	case SketchToolKind::Line: {
		if ((m_hover.cursor - m_anchor->point).Length() <= kMinimumLength) {
			SetStatus("sandbox.msg.zero.length.choose.another.point", true);
			return false;
		}
		return CommitLine(m_hover.cursor, m_hover.existing, m_hover.origin, m_hover.axis, NONE);
	}
	case SketchToolKind::Rectangle: {
		const double factor = m_anchor->fromCenter ? 2.0 : 1.0;
		const double width = std::fabs(m_hover.cursor.x - m_anchor->point.x) * factor;
		const double height = std::fabs(m_hover.cursor.y - m_anchor->point.y) * factor;
		if (width <= kMinimumLength || height <= kMinimumLength) {
			SetStatus("sandbox.msg.rectangle.with.a.zero.side.choose.another", true);
			return false;
		}
		return CommitRectangle(width, height, m_anchor->fromCenter);
	}
	case SketchToolKind::Circle: {
		if ((m_hover.cursor - m_anchor->point).Length() <= kMinimumLength) {
			SetStatus("sandbox.msg.zero.radius.choose.another.point", true);
			return false;
		}
		return CommitCircle(m_hover.cursor, m_hover.existing, m_hover.origin);
	}
	case SketchToolKind::Select: break;
	}
	return false;
}

Constraint SketchController::MakeConstraint(ConstraintKind kind, std::vector<PointId> points,
											std::vector<CurveId> curves, ParameterId parameter) {
	Constraint constraint;
	constraint.kind = kind;
	constraint.points = std::move(points);
	constraint.curves = std::move(curves);
	constraint.parameter = parameter;
	return constraint;
}

bool SketchController::ShapeIndexFree(uint32_t index, std::initializer_list<String> prefixes) const {
	for (const String &prefix : prefixes) {
		const String name = String::Format("{}_{}", prefix, index);
		if (m_parameters.Find(std::string_view(name)).IsSome())
			return false;
	}
	return true;
}

Option<ParameterId> SketchController::AddLengthParameter(const String &prefix, uint32_t index, double meters) {
	const String name = String::Format("{}_{}", prefix, index);
	const String expression = String::Format("{:.12g} m", meters);
	Result<ParameterId, String> added = m_parameters.Add(name, expression, MeasureKind::Length);
	if (added.IsError()) {
		SetStatus(added.Error(), true);
		return NONE;
	}
	return Some(added.Value());
}

bool SketchController::Finish(const String &message) {
	if (Option<String> error = SyncDrivingValues(m_sketch, m_parameters)) {
		SetStatus(error.Unwrap(), true);
		return false;
	}
	const SketchSolver solver;
	const SolveReport report = solver.Solve(m_sketch);
	if (!report.ok) {
		SetStatus(report.message.IsEmpty() ? Phrase("sandbox.msg.incompatible.constraints.2") : report.message, true);
		return false;
	}
	SetStatus(message, false);
	return true;
}

bool SketchController::CommitLine(const Vec2d &endPoint, Option<PointId> endExisting, bool endOrigin, AxisLock axis,
								  Option<ParameterId> lengthParameter) {
	if (!m_anchor)
		return false;
	if ((endPoint - m_anchor->point).Length() <= kMinimumLength) {
		SetStatus("sandbox.msg.zero.length.choose.another.point", true);
		return false;
	}
	const PointId start = m_anchor->existing ? m_anchor->existing.Unwrap()
											 : m_sketch.AddPoint(m_anchor->point, m_anchor->origin);
	const PointId end = endExisting ? endExisting.Unwrap() : m_sketch.AddPoint(endPoint, endOrigin);
	if (start == end) {
		SetStatus("sandbox.msg.zero.length.choose.another.point", true);
		return false;
	}
	const CurveId line = m_sketch.AddLine(start, end);
	if (axis == AxisLock::Horizontal)
		static_cast<void>(m_sketch.AddConstraint(MakeConstraint(ConstraintKind::Horizontal, {}, {line})));
	else if (axis == AxisLock::Vertical)
		static_cast<void>(m_sketch.AddConstraint(MakeConstraint(ConstraintKind::Vertical, {}, {line})));
	if (lengthParameter)
		static_cast<void>(m_sketch.AddConstraint(
			MakeConstraint(ConstraintKind::Distance, {start, end}, {}, lengthParameter.Unwrap())));

	const double length = (endPoint - m_anchor->point).Length();
	const String message = Phrase("sandbox.msg.line", FormatQuantity(Quantity::Meters(length), m_units));
	if (!Finish(message))
		return false;
	Anchor next;
	next.point = endPoint;
	next.existing = Some(end);
	m_anchor = Some(next); // enchaînement : le segment suivant repart de l'extrémité
	return true;
}

bool SketchController::CommitRectangle(double width, double height, bool fromCenter) {
	if (!m_anchor)
		return false;
	if (width <= kMinimumLength || height <= kMinimumLength) {
		SetStatus("sandbox.msg.rectangle.with.a.zero.side", true);
		return false;
	}
	uint32_t index = m_nextIndex;
	while (!ShapeIndexFree(index, {WidthName(), HeightName()}))
		++index;

	const Vec2d base = m_anchor->point;
	const double halfWidth = width * 0.5;
	const double halfHeight = height * 0.5;
	PointId center = modeling::sketch::kInvalidId;
	std::array<Vec2d, 4> corners;
	if (fromCenter) {
		center = m_anchor->existing ? m_anchor->existing.Unwrap() : m_sketch.AddPoint(base, m_anchor->origin);
		corners = {base + Vec2d{-halfWidth, -halfHeight}, base + Vec2d{halfWidth, -halfHeight},
				   base + Vec2d{halfWidth, halfHeight}, base + Vec2d{-halfWidth, halfHeight}};
	} else {
		double signX = 1.0;
		double signY = 1.0;
		if (m_hover.valid) {
			if (m_hover.cursor.x < base.x)
				signX = -1.0;
			if (m_hover.cursor.y < base.y)
				signY = -1.0;
		}
		corners = {base, base + Vec2d{signX * width, 0.0}, base + Vec2d{signX * width, signY * height},
				   base + Vec2d{0.0, signY * height}};
	}

	std::array<PointId, 4> ids{};
	for (size_t i = 0; i < ids.size(); ++i) {
		if (i == 0 && !fromCenter && m_anchor->existing) {
			ids[i] = m_anchor->existing.Unwrap();
		} else {
			const bool fixed = i == 0 && !fromCenter && m_anchor->origin;
			ids[i] = m_sketch.AddPoint(corners[i], fixed);
		}
	}

	const CurveId bottom = m_sketch.AddLine(ids[0], ids[1]);
	const CurveId right = m_sketch.AddLine(ids[1], ids[2]);
	const CurveId top = m_sketch.AddLine(ids[2], ids[3]);
	const CurveId left = m_sketch.AddLine(ids[3], ids[0]);

	const Option<ParameterId> widthParameter = AddLengthParameter(WidthName(), index, width);
	if (!widthParameter)
		return false;
	const Option<ParameterId> heightParameter = AddLengthParameter(HeightName(), index, height);
	if (!heightParameter)
		return false;

	static_cast<void>(m_sketch.AddConstraint(MakeConstraint(ConstraintKind::Horizontal, {}, {bottom})));
	static_cast<void>(m_sketch.AddConstraint(MakeConstraint(ConstraintKind::Horizontal, {}, {top})));
	static_cast<void>(m_sketch.AddConstraint(MakeConstraint(ConstraintKind::Vertical, {}, {right})));
	static_cast<void>(m_sketch.AddConstraint(MakeConstraint(ConstraintKind::Vertical, {}, {left})));
	static_cast<void>(m_sketch.AddConstraint(
		MakeConstraint(ConstraintKind::Distance, {ids[0], ids[1]}, {}, widthParameter.Unwrap())));
	static_cast<void>(m_sketch.AddConstraint(
		MakeConstraint(ConstraintKind::Distance, {ids[1], ids[2]}, {}, heightParameter.Unwrap())));
	if (fromCenter) {
		// La diagonale de construction fixe le centre au milieu du rectangle sans polluer les profils.
		const CurveId diagonal = m_sketch.AddLine(ids[0], ids[2], true);
		static_cast<void>(m_sketch.AddConstraint(MakeConstraint(ConstraintKind::Midpoint, {center}, {diagonal})));
	}

	const String message = Phrase("sandbox.msg.rectangle", FormatQuantity(Quantity::Meters(width), m_units),
										  FormatQuantity(Quantity::Meters(height), m_units));
	if (!Finish(message))
		return false;
	m_nextIndex = index + 1;
	m_anchor = NONE;
	return true;
}

bool SketchController::CommitCircle(const Vec2d &rimPoint, Option<PointId> rimExisting, bool rimOrigin) {
	if (!m_anchor)
		return false;
	const Vec2d centerPoint = m_anchor->point;
	const double radius = (rimPoint - centerPoint).Length();
	if (radius <= kMinimumLength) {
		SetStatus("sandbox.msg.zero.radius", true);
		return false;
	}
	uint32_t index = m_nextIndex;
	while (!ShapeIndexFree(index, {RadiusName()}))
		++index;

	const PointId center = m_anchor->existing ? m_anchor->existing.Unwrap()
											  : m_sketch.AddPoint(centerPoint, m_anchor->origin);
	const PointId rim = rimExisting ? rimExisting.Unwrap() : m_sketch.AddPoint(rimPoint, rimOrigin);
	if (center == rim) {
		SetStatus("sandbox.msg.zero.radius", true);
		return false;
	}
	const CurveId circle = m_sketch.AddCircle(center, rim);
	const Option<ParameterId> radiusParameter = AddLengthParameter(RadiusName(), index, radius);
	if (!radiusParameter)
		return false;
	static_cast<void>(m_sketch.AddConstraint(
		MakeConstraint(ConstraintKind::Radius, {}, {circle}, radiusParameter.Unwrap())));

	const String message = Phrase("sandbox.msg.circle.radius", FormatQuantity(Quantity::Meters(radius), m_units));
	if (!Finish(message))
		return false;
	m_nextIndex = index + 1;
	m_anchor = NONE;
	return true;
}

Result<Quantity, String> SketchController::EvaluateLength(const String &text) const {
	const modeling::parametric::ParameterLookup lookup = [this](std::string_view name) -> Option<Quantity> {
		if (const Option<ParameterId> id = m_parameters.Find(name))
			return m_parameters.Get(id.Unwrap());
		return NONE;
	};
	return modeling::parametric::EvaluateExpression(std::string_view(text), MeasureKind::Length, lookup, m_units);
}

Option<double> SketchController::ParseLengthField(const String &field) {
	const Result<Quantity, String> value = EvaluateLength(field);
	if (value.IsError()) {
		SetStatus(value.Error(), true);
		return NONE;
	}
	if (value.Value().si <= kMinimumLength) {
		SetStatus("sandbox.msg.the.dimension.must.be.strictly.positive", true);
		return NONE;
	}
	return Some(value.Value().si);
}

bool SketchController::ApplyTyped(const String &text) {
	if (text.Trim().IsEmpty()) {
		SetStatus("sandbox.msg.nothing.typed", true);
		return false;
	}
	if (m_tool == SketchToolKind::Select) {
		SetStatus("sandbox.msg.choose.a.sketch.tool", true);
		return false;
	}
	if (!m_anchor) {
		SetStatus("sandbox.msg.click.a.first.point.beforehand", true);
		return false;
	}
	const modeling::sketch::Sketch sketchBefore = m_sketch;
	const modeling::parametric::ParameterTable parametersBefore = m_parameters;
	const uint32_t indexBefore = m_nextIndex;
	if (ApplyTypedMutation(text))
		return true;
	m_sketch = sketchBefore;
	m_parameters = parametersBefore;
	m_nextIndex = indexBefore;
	return false;
}

bool SketchController::ApplyTypedMutation(const String &text) {
	if (!m_anchor)
		return false;
	const std::vector<String> fields = text.Split(';');
	switch (m_tool) {
	case SketchToolKind::Line: {
		if (fields.size() != 1) {
			SetStatus("sandbox.msg.a.single.length.is.expected.for.a.line", true);
			return false;
		}
		const Option<double> length = ParseLengthField(fields[0]);
		if (!length)
			return false;
		Vec2d direction{1.0, 0.0};
		AxisLock axis = AxisLock::Horizontal;
		if (m_hover.valid) {
			const Vec2d delta = m_hover.cursor - m_anchor->point;
			if (delta.Length() > 1e-12) {
				direction = Normalized(delta);
				axis = m_hover.axis;
			}
		}
		const Vec2d endPoint = m_anchor->point + direction * length.Unwrap();
		uint32_t index = m_nextIndex;
		while (!ShapeIndexFree(index, {LengthName()}))
			++index;
		const Option<ParameterId> parameter = AddLengthParameter(LengthName(), index, length.Unwrap());
		if (!parameter)
			return false;
		if (!CommitLine(endPoint, NONE, false, axis, parameter))
			return false;
		m_nextIndex = index + 1;
		return true;
	}
	case SketchToolKind::Rectangle: {
		if (fields.size() > 2) {
			SetStatus("sandbox.msg.two.dimensions.at.most.width.height", true);
			return false;
		}
		Option<double> typedWidth = NONE;
		Option<double> typedHeight = NONE;
		if (!fields.empty() && !fields[0].Trim().IsEmpty()) {
			typedWidth = ParseLengthField(fields[0]);
			if (!typedWidth)
				return false;
		}
		if (fields.size() == 2 && !fields[1].Trim().IsEmpty()) {
			typedHeight = ParseLengthField(fields[1]);
			if (!typedHeight)
				return false;
		}
		if (fields.size() == 1 && !typedWidth) {
			SetStatus("sandbox.msg.a.width.or.a.height.is.expected", true);
			return false;
		}
		if (!typedWidth && !typedHeight) {
			SetStatus("sandbox.msg.type.at.least.one.dimension.width.height", true);
			return false;
		}
		const double factor = m_anchor->fromCenter ? 2.0 : 1.0;
		double cursorWidth = 0.0;
		double cursorHeight = 0.0;
		if (m_hover.valid) {
			cursorWidth = std::fabs(m_hover.cursor.x - m_anchor->point.x) * factor;
			cursorHeight = std::fabs(m_hover.cursor.y - m_anchor->point.y) * factor;
		}
		const double width = typedWidth ? typedWidth.Unwrap() : cursorWidth;
		const double height = typedHeight ? typedHeight.Unwrap() : cursorHeight;
		if (width <= kMinimumLength || height <= kMinimumLength) {
			SetStatus("sandbox.msg.zero.dimension.move.the.cursor.or.type.width", true);
			return false;
		}
		return CommitRectangle(width, height, m_anchor->fromCenter);
	}
	case SketchToolKind::Circle: {
		if (fields.size() != 1) {
			SetStatus("sandbox.msg.a.single.radius.is.expected.for.a.circle", true);
			return false;
		}
		const Option<double> radius = ParseLengthField(fields[0]);
		if (!radius)
			return false;
		Vec2d direction{1.0, 0.0};
		if (m_hover.valid) {
			const Vec2d delta = m_hover.cursor - m_anchor->point;
			if (delta.Length() > 1e-12)
				direction = Normalized(delta);
		}
		return CommitCircle(m_anchor->point + direction * radius.Unwrap(), NONE, false);
	}
	case SketchToolKind::Select: break;
	}
	return false;
}

bool SketchController::SetDimension(ConstraintId constraintId, const String &expression) {
	if (constraintId >= m_sketch.constraints.size()) {
		SetStatus("sandbox.msg.constraint.not.found", true);
		return false;
	}
	const Constraint &constraint = m_sketch.constraints[constraintId];
	if (constraint.parameter == kNoParameter) {
		SetStatus("sandbox.msg.this.constraint.is.not.driven.by.a.parameter", true);
		return false;
	}
	if (constraint.kind != ConstraintKind::Distance && constraint.kind != ConstraintKind::Radius &&
		constraint.kind != ConstraintKind::Diameter && constraint.kind != ConstraintKind::Angle) {
		SetStatus("sandbox.msg.this.constraint.is.not.a.driving.dimension", true);
		return false;
	}
	const modeling::sketch::Sketch sketchBefore = m_sketch;
	const modeling::parametric::ParameterTable parametersBefore = m_parameters;
	if (const Option<String> error = m_parameters.Set(constraint.parameter, expression)) {
		SetStatus(error.Unwrap(), true);
		m_sketch = sketchBefore;
		m_parameters = parametersBefore;
		return false;
	}
	const Option<Quantity> value = m_parameters.Get(constraint.parameter);
	const bool lengthDimension = constraint.kind != ConstraintKind::Angle;
	if (lengthDimension && value && value->si <= kMinimumLength) {
		SetStatus("sandbox.msg.the.dimension.must.be.strictly.positive", true);
		m_sketch = sketchBefore;
		m_parameters = parametersBefore;
		return false;
	}
	if (!Finish(Phrase("sandbox.msg.dimension.updated", FormatQuantity(value.Unwrap(), m_units)))) {
		m_sketch = sketchBefore;
		m_parameters = parametersBefore;
		return false;
	}
	return true;
}

bool SketchController::Solve() {
	const modeling::sketch::Sketch sketchBefore = m_sketch;
	const modeling::parametric::ParameterTable parametersBefore = m_parameters;
	if (!Finish("sandbox.msg.sketch.solved")) {
		m_sketch = sketchBefore;
		m_parameters = parametersBefore;
		return false;
	}
	return true;
}

SketchPreview SketchController::Preview() const {
	SketchPreview preview;
	// Courbes déjà validées (les courbes de construction sont en pointillés).
	for (const Curve &curve : m_sketch.curves) {
		auto &target = curve.construction ? preview.guides : preview.lines;
		if (curve.kind == CurveKind::Line) {
			target.emplace_back(m_plane.ToWorld(m_sketch.points[curve.a].p), m_plane.ToWorld(m_sketch.points[curve.b].p));
		} else if (curve.kind == CurveKind::Circle) {
			AppendCircle(m_plane, m_sketch.points[curve.a].p, m_sketch.points[curve.b].p, target);
		} else if (curve.kind == CurveKind::Arc) {
			AppendArc(m_plane, m_sketch.points[curve.a].p, m_sketch.points[curve.b].p, m_sketch.points[curve.c].p, target);
		}
	}
	for (const SketchPoint &point : m_sketch.points)
		preview.vertices.push_back(m_plane.ToWorld(point.p));
	if (m_anchor) {
		preview.vertices.push_back(m_plane.ToWorld(m_anchor->point));
		if (m_hover.valid)
			preview.vertices.push_back(m_plane.ToWorld(m_hover.cursor));
	}

	switch (m_tool) {
	case SketchToolKind::Select:
		preview.hint = "sandbox.msg.choose.a.sketch.tool.line.rectangle.circle";
		break;
	case SketchToolKind::Line:
		if (!m_anchor) {
			preview.hint = "sandbox.msg.click.the.starting.point.of.the.line";
		} else {
			preview.hint = "sandbox.msg.click.the.end.point.or.type.a.length";
			if (m_hover.valid) {
				const Vec2d end = m_hover.cursor;
				preview.lines.emplace_back(m_plane.ToWorld(m_anchor->point), m_plane.ToWorld(end));
				preview.measure = Phrase("sandbox.msg.length", FormatQuantity(Quantity::Meters((end - m_anchor->point).Length()), m_units));
			}
		}
		break;
	case SketchToolKind::Rectangle:
		if (!m_anchor) {
			preview.hint = "sandbox.msg.click.the.first.corner.of.the.rectangle.ctrl";
		} else {
			preview.hint = "sandbox.msg.click.the.opposite.corner.or.type.width.height";
			if (m_hover.valid) {
				const Vec2d base = m_anchor->point;
				const double factor = m_anchor->fromCenter ? 2.0 : 1.0;
				const double width = std::fabs(m_hover.cursor.x - base.x) * factor;
				const double height = std::fabs(m_hover.cursor.y - base.y) * factor;
				std::array<Vec2d, 4> corners;
				if (m_anchor->fromCenter) {
					const Vec2d half{width * 0.5, height * 0.5};
					corners = {base + Vec2d{-half.x, -half.y}, base + Vec2d{half.x, -half.y},
							   base + Vec2d{half.x, half.y}, base + Vec2d{-half.x, half.y}};
				} else {
					const double signX = m_hover.cursor.x < base.x ? -1.0 : 1.0;
					const double signY = m_hover.cursor.y < base.y ? -1.0 : 1.0;
					corners = {base, base + Vec2d{signX * width, 0.0}, base + Vec2d{signX * width, signY * height},
							   base + Vec2d{0.0, signY * height}};
				}
				for (size_t i = 0; i < corners.size(); ++i)
					preview.lines.emplace_back(m_plane.ToWorld(corners[i]), m_plane.ToWorld(corners[(i + 1) % corners.size()]));
				preview.guides.emplace_back(m_plane.ToWorld(base), m_plane.ToWorld(m_hover.cursor));
				preview.measure = Phrase("sandbox.msg.size", FormatQuantity(Quantity::Meters(width), m_units),
												 FormatQuantity(Quantity::Meters(height), m_units));
			}
		}
		break;
	case SketchToolKind::Circle:
		if (!m_anchor) {
			preview.hint = "sandbox.msg.click.the.centre.of.the.circle";
		} else {
			preview.hint = "sandbox.msg.click.a.point.of.the.radius.or.type.a.radius";
			if (m_hover.valid) {
				const Vec2d center = m_anchor->point;
				const double radius = (m_hover.cursor - center).Length();
				AppendPolyline(m_plane, center, radius, 48, preview.lines);
				preview.guides.emplace_back(m_plane.ToWorld(center), m_plane.ToWorld(m_hover.cursor));
				preview.measure = Phrase("sandbox.msg.radius.2", FormatQuantity(Quantity::Meters(radius), m_units));
			}
		}
		break;
	}
	if (m_hover.valid)
		preview.inference = m_hover.inference;
	return preview;
}

} // namespace sandbox
