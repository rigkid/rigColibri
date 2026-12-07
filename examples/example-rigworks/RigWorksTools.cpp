#include "RigWorksTools.h"

#include "ecs/MEcs.h"
#include "packs/rigComponent/src/rig/create.h"
#include "CRelationship.h"
#include "DocumentEnvelope.h"
#include "LlmChat.h"
#include "LlmEcsTools.h"
#include "LlmWorkspaceTools.h"
#include "rigProject.h"

#include <algorithm>
#include <filesystem>
#include <spdlog/spdlog.h>

namespace {

using rigkit::json;

bool parseRgba(const json& args, const char* key, float out[4]) {
	if (!args.contains(key) || !args[key].is_array()) {
		return false;
	}
	const auto& arr = args[key];
	if (arr.size() < 3 || arr.size() > 4) {
		return false;
	}
	for (size_t i = 0; i < arr.size(); ++i) {
		if (!arr[i].is_number()) {
			return false;
		}
		out[i] = std::clamp(arr[i].get<float>(), 0.f, 1.f);
	}
	out[3] = arr.size() == 4 ? out[3] : 1.f;
	return true;
}

rigkit::ecs::CDrawStyle parseDrawStyle(const json& args, bool strokeOnlyDefault = false) {
	float fillRgba[4] = {0.9f, 0.9f, 0.95f, 1.f};
	float strokeRgba[4] = {1.f, 1.f, 1.f, 1.f};
	const bool hasFill = parseRgba(args, "fill", fillRgba);
	const bool hasStroke = parseRgba(args, "stroke", strokeRgba);
	const float strokeWidth = std::clamp(args.value("strokeWidth", 2.f), 0.5f, 64.f);

	rigkit::ecs::CDrawStyle style;
	if (!hasFill && !hasStroke) {
		if (strokeOnlyDefault) {
			style.hasFill = false;
			style.hasStroke = true;
			style.setStrokeColor(strokeRgba[0], strokeRgba[1], strokeRgba[2], strokeRgba[3]);
			style.strokeWidth = strokeWidth;
		} else {
			style.hasFill = true;
			style.hasStroke = false;
			style.setFillColor(fillRgba[0], fillRgba[1], fillRgba[2], fillRgba[3]);
		}
		return style;
	}

	style.hasFill = hasFill;
	if (hasFill) {
		style.setFillColor(fillRgba[0], fillRgba[1], fillRgba[2], fillRgba[3]);
	}
	style.hasStroke = hasStroke;
	if (hasStroke) {
		style.setStrokeColor(strokeRgba[0], strokeRgba[1], strokeRgba[2], strokeRgba[3]);
		style.strokeWidth = strokeWidth;
	}
	return style;
}

bool resolveOptionalParent(rigkit::MEcs& ecs, const json& args, entt::entity& outParent,
						   std::string& err) {
	outParent = entt::null;
	if (!args.contains("parent") || args["parent"].is_null()) {
		return true;
	}
	if (!args["parent"].is_number_integer()) {
		err = "parent must be an integer entity id or null";
		return false;
	}
	const auto id = static_cast<entt::id_type>(args["parent"].get<long long>());
	const entt::entity p = static_cast<entt::entity>(id);
	if (!ecs.registry().valid(p)) {
		err = "parent entity does not exist: " + std::to_string(id);
		return false;
	}
	outParent = p;
	return true;
}

std::string entityCreatedJson(rigkit::MEcs& ecs, entt::entity e, const char* schemaId) {
	return json{{"entity", static_cast<long long>(entt::to_integral(e))},
				{"name", ecs.entityName(e)},
				{"schema", schemaId}}
		.dump();
}

json rgbaSchema() {
	return {{"type", "array"}, {"items", {{"type", "number"}}}};
}

std::string toolCreateRect(rigkit::MEcs& ecs, const json& args, std::string& err) {
	entt::entity parent = entt::null;
	if (!resolveOptionalParent(ecs, args, parent, err)) {
		return {};
	}
	const float x = args.value("x", 360.f);
	const float y = args.value("y", 180.f);
	const float w = args.value("width", 120.f);
	const float h = args.value("height", 80.f);
	if (w <= 0.f || h <= 0.f) {
		err = "width and height must be > 0";
		return {};
	}
	const std::string name = args.value("name", "rect");
	const entt::entity e = rig::makeRect(ecs, x, y, w, h, parseDrawStyle(args), name);
	if (parent != entt::null) {
		rig::parentTo(ecs, e, parent);
	}
	return entityCreatedJson(ecs, e, "rig.geometry.rectangle");
}

std::string toolCreateCircle(rigkit::MEcs& ecs, const json& args, std::string& err) {
	entt::entity parent = entt::null;
	if (!resolveOptionalParent(ecs, args, parent, err)) {
		return {};
	}
	const float x = args.value("x", 500.f);
	const float y = args.value("y", 260.f);
	const float r = args.value("radius", 48.f);
	if (r <= 0.f) {
		err = "radius must be > 0";
		return {};
	}
	const std::string name = args.value("name", "circle");
	const entt::entity e = rig::makeCircle(ecs, x, y, r, parseDrawStyle(args), name);
	if (parent != entt::null) {
		rig::parentTo(ecs, e, parent);
	}
	return entityCreatedJson(ecs, e, "rig.geometry.ellipse");
}

std::string toolCreateEllipse(rigkit::MEcs& ecs, const json& args, std::string& err) {
	entt::entity parent = entt::null;
	if (!resolveOptionalParent(ecs, args, parent, err)) {
		return {};
	}
	const float x = args.value("x", 500.f);
	const float y = args.value("y", 260.f);
	const float w = args.value("width", 140.f);
	const float h = args.value("height", 80.f);
	if (w <= 0.f || h <= 0.f) {
		err = "width and height must be > 0";
		return {};
	}
	const std::string name = args.value("name", "ellipse");
	const entt::entity e = rig::makeEllipse(ecs, x, y, w, h, parseDrawStyle(args), name);
	if (parent != entt::null) {
		rig::parentTo(ecs, e, parent);
	}
	return entityCreatedJson(ecs, e, "rig.geometry.ellipse");
}

std::string toolCreateLine(rigkit::MEcs& ecs, const json& args, std::string& err) {
	entt::entity parent = entt::null;
	if (!resolveOptionalParent(ecs, args, parent, err)) {
		return {};
	}
	const float x1 = args.value("x1", 320.f);
	const float y1 = args.value("y1", 200.f);
	const float x2 = args.value("x2", 620.f);
	const float y2 = args.value("y2", 200.f);
	const std::string name = args.value("name", "line");
	const entt::entity e = rig::makeLine(ecs, x1, y1, x2, y2, parseDrawStyle(args, true), name);
	if (parent != entt::null) {
		rig::parentTo(ecs, e, parent);
	}
	return entityCreatedJson(ecs, e, "rig.geometry.line");
}

std::string toolCreatePolygon(rigkit::MEcs& ecs, const json& args, std::string& err) {
	entt::entity parent = entt::null;
	if (!resolveOptionalParent(ecs, args, parent, err)) {
		return {};
	}
	const float x = args.value("x", 520.f);
	const float y = args.value("y", 280.f);
	const float r = args.value("radius", 60.f);
	const int sides = std::clamp(args.value("sides", 6), 3, 64);
	const float rot = args.value("rotation", 0.f);
	if (r <= 0.f) {
		err = "radius must be > 0";
		return {};
	}
	const std::string name = args.value("name", "polygon");
	const entt::entity e =
		rig::makeRegularPolygon(ecs, x, y, r, sides, rot, parseDrawStyle(args), name);
	if (parent != entt::null) {
		rig::parentTo(ecs, e, parent);
	}
	return entityCreatedJson(ecs, e, "rig.geometry.regular_polygon");
}

std::string toolCreateStar(rigkit::MEcs& ecs, const json& args, std::string& err) {
	entt::entity parent = entt::null;
	if (!resolveOptionalParent(ecs, args, parent, err)) {
		return {};
	}
	const float x = args.value("x", 520.f);
	const float y = args.value("y", 280.f);
	const float r = args.value("radius", 64.f);
	const float inner = args.value("innerRadius", r * 0.45f);
	const int points = std::clamp(args.value("points", 5), 3, 32);
	const float rot = args.value("rotation", -90.f);
	if (r <= 0.f || inner <= 0.f || inner >= r) {
		err = "need 0 < innerRadius < radius";
		return {};
	}
	const std::string name = args.value("name", "star");
	const entt::entity e =
		rig::makeStar(ecs, x, y, r, inner, points, rot, parseDrawStyle(args), name);
	if (parent != entt::null) {
		rig::parentTo(ecs, e, parent);
	}
	return entityCreatedJson(ecs, e, "rig.geometry.star");
}

std::string toolCreateRing(rigkit::MEcs& ecs, const json& args, std::string& err) {
	entt::entity parent = entt::null;
	if (!resolveOptionalParent(ecs, args, parent, err)) {
		return {};
	}
	const float x = args.value("x", 520.f);
	const float y = args.value("y", 280.f);
	const float outer = args.value("outerRadius", 70.f);
	const float inner = args.value("innerRadius", 42.f);
	if (outer <= 0.f || inner <= 0.f || inner >= outer) {
		err = "need 0 < innerRadius < outerRadius";
		return {};
	}
	const std::string name = args.value("name", "ring");
	const entt::entity e = rig::makeRing(ecs, x, y, outer, inner, parseDrawStyle(args), name);
	if (parent != entt::null) {
		rig::parentTo(ecs, e, parent);
	}
	return entityCreatedJson(ecs, e, "rig.geometry.ring");
}

std::string toolCreateGroup(rigkit::MEcs& ecs, const json& args, std::string& err) {
	entt::entity parent = entt::null;
	if (!resolveOptionalParent(ecs, args, parent, err)) {
		return {};
	}
	const float x = args.value("x", 0.f);
	const float y = args.value("y", 0.f);
	const std::string name = args.value("name", "group");
	const entt::entity e = rig::makeGroup(ecs, {x, y, 0.f}, name);
	if (parent != entt::null) {
		rig::parentTo(ecs, e, parent);
	}
	return entityCreatedJson(ecs, e, "rig.spatial.group");
}

std::string toolParentEntity(rigkit::MEcs& ecs, const json& args, std::string& err) {
	if (!args.contains("entity") || !args["entity"].is_number_integer()) {
		err = "entity must be an integer id";
		return {};
	}
	const auto id = static_cast<entt::id_type>(args["entity"].get<long long>());
	const entt::entity child = static_cast<entt::entity>(id);
	if (!ecs.registry().valid(child)) {
		err = "no such entity: " + std::to_string(id);
		return {};
	}
	entt::entity parent = entt::null;
	if (!resolveOptionalParent(ecs, args, parent, err)) {
		return {};
	}
	if (parent == child) {
		err = "entity cannot parent itself";
		return {};
	}
	if (parent == entt::null) {
		if (ecs.registry().all_of<rigkit::ecs::CRelationship>(child)) {
			ecs.registry().remove<rigkit::ecs::CRelationship>(child);
		}
		return "unparented";
	}
	rig::parentTo(ecs, child, parent);
	return "ok";
}

std::string toolDeleteEntity(rigkit::MEcs& ecs, const json& args, std::string& err) {
	if (!args.contains("entity") || !args["entity"].is_number_integer()) {
		err = "entity must be an integer id";
		return {};
	}
	const auto id = static_cast<entt::id_type>(args["entity"].get<long long>());
	const entt::entity e = static_cast<entt::entity>(id);
	if (!ecs.registry().valid(e)) {
		err = "no such entity: " + std::to_string(id);
		return {};
	}
	if (e == rigkit::project::documentEntity(ecs.registry())) {
		err = "cannot delete the document envelope entity";
		return {};
	}
	ecs.destroyEntity(e);
	return "deleted";
}

} // namespace

const char* rigWorksSystemPrompt() {
	return R"(RigWorks scene assistant in RigKit (NO CODE JUST DATA).
Entities carry POD components keyed by `rig.*` schema ids (`rig.spatial.transform`, `rig.spatial.relationship`, `rig.spatial.group`, `rig.geometry.rectangle`, `rig.geometry.ellipse`, `rig.geometry.line`, `rig.geometry.regular_polygon`, `rig.geometry.star`, `rig.geometry.ring`, `rig.paint.fill_stroke`, `rig.meta.named`).
2D canvas: (0,0) top-left, +X right, +Y down; visible area x 300..820, y 90..520.
Colors: `fill`/`stroke` are `[r,g,b]` or `[r,g,b,a]` floats 0..1.
Call `rig_create_*` tools directly when asked to draw; use `rig_create_group` + `parent` for multi-part objects (child coords are local); inspect with `ecs_list_entities`/`ecs_inspect_entity`; export `.rig` JSON via `rig_export_document`.)";
}

void registerRigWorksTools(rigkit::LlmChat& chat, std::shared_ptr<rigkit::rigProject> project,
						   std::function<std::string()> workspaceRoot) {
	rigkit::llmAddEcsTools(chat);

	const json num = {{"type", "number"}};
	const json integer = {{"type", "integer"}};
	const json str = {{"type", "string"}};
	const json parent = {{"type", {"integer", "null"}}};
	const json rgba = rgbaSchema();

	{
		rigkit::LlmToolDef t;
		t.name = "rig_create_rect";
		t.description = "Create rig.geometry.rectangle (x, y top-left; width, height > 0).";
		t.parameters = {{"type", "object"},
						{"properties",
						 {{"x", num},
						  {"y", num},
						  {"width", num},
						  {"height", num},
						  {"name", str},
						  {"fill", rgba},
						  {"stroke", rgba},
						  {"strokeWidth", num},
						  {"parent", parent}}},
						{"required", json::array({"x", "y", "width", "height"})}};
		t.fn = toolCreateRect;
		chat.addTool(std::move(t));
	}

	{
		rigkit::LlmToolDef t;
		t.name = "rig_create_circle";
		t.description = "Create circle (rig.geometry.ellipse; x, y center; radius > 0).";
		t.parameters = {{"type", "object"},
						{"properties",
						 {{"x", num},
						  {"y", num},
						  {"radius", num},
						  {"name", str},
						  {"fill", rgba},
						  {"stroke", rgba},
						  {"strokeWidth", num},
						  {"parent", parent}}},
						{"required", json::array({"x", "y", "radius"})}};
		t.fn = toolCreateCircle;
		chat.addTool(std::move(t));
	}

	{
		rigkit::LlmToolDef t;
		t.name = "rig_create_ellipse";
		t.description = "Create rig.geometry.ellipse (x, y center; width, height > 0).";
		t.parameters = {{"type", "object"},
						{"properties",
						 {{"x", num},
						  {"y", num},
						  {"width", num},
						  {"height", num},
						  {"name", str},
						  {"fill", rgba},
						  {"stroke", rgba},
						  {"strokeWidth", num},
						  {"parent", parent}}},
						{"required", json::array({"x", "y", "width", "height"})}};
		t.fn = toolCreateEllipse;
		chat.addTool(std::move(t));
	}

	{
		rigkit::LlmToolDef t;
		t.name = "rig_create_line";
		t.description = "Create rig.geometry.line from (x1,y1) to (x2,y2).";
		t.parameters = {{"type", "object"},
						{"properties",
						 {{"x1", num},
						  {"y1", num},
						  {"x2", num},
						  {"y2", num},
						  {"name", str},
						  {"stroke", rgba},
						  {"strokeWidth", num},
						  {"parent", parent}}},
						{"required", json::array({"x1", "y1", "x2", "y2"})}};
		t.fn = toolCreateLine;
		chat.addTool(std::move(t));
	}

	{
		rigkit::LlmToolDef t;
		t.name = "rig_create_polygon";
		t.description = "Create rig.geometry.regular_polygon (x, y center; sides >= 3).";
		t.parameters = {{"type", "object"},
						{"properties",
						 {{"x", num},
						  {"y", num},
						  {"radius", num},
						  {"sides", integer},
						  {"rotation", num},
						  {"name", str},
						  {"fill", rgba},
						  {"stroke", rgba},
						  {"strokeWidth", num},
						  {"parent", parent}}},
						{"required", json::array({"x", "y", "radius", "sides"})}};
		t.fn = toolCreatePolygon;
		chat.addTool(std::move(t));
	}

	{
		rigkit::LlmToolDef t;
		t.name = "rig_create_star";
		t.description = "Create rig.geometry.star (x, y center; 0 < innerRadius < radius).";
		t.parameters = {{"type", "object"},
						{"properties",
						 {{"x", num},
						  {"y", num},
						  {"radius", num},
						  {"innerRadius", num},
						  {"points", integer},
						  {"rotation", num},
						  {"name", str},
						  {"fill", rgba},
						  {"stroke", rgba},
						  {"strokeWidth", num},
						  {"parent", parent}}},
						{"required", json::array({"x", "y", "radius"})}};
		t.fn = toolCreateStar;
		chat.addTool(std::move(t));
	}

	{
		rigkit::LlmToolDef t;
		t.name = "rig_create_ring";
		t.description = "Create rig.geometry.ring (x, y center; 0 < innerRadius < outerRadius).";
		t.parameters = {{"type", "object"},
						{"properties",
						 {{"x", num},
						  {"y", num},
						  {"outerRadius", num},
						  {"innerRadius", num},
						  {"name", str},
						  {"fill", rgba},
						  {"stroke", rgba},
						  {"strokeWidth", num},
						  {"parent", parent}}},
						{"required", json::array({"x", "y", "outerRadius", "innerRadius"})}};
		t.fn = toolCreateRing;
		chat.addTool(std::move(t));
	}

	{
		rigkit::LlmToolDef t;
		t.name = "rig_create_group";
		t.description = "Create rig.spatial.group parent entity; pass its id as parent.";
		t.parameters = {{"type", "object"},
						{"properties", {{"x", num}, {"y", num}, {"name", str}, {"parent", parent}}},
						{"required", json::array({"name"})}};
		t.fn = toolCreateGroup;
		chat.addTool(std::move(t));
	}

	{
		rigkit::LlmToolDef t;
		t.name = "rig_parent_entity";
		t.description = "Set rig.spatial.relationship parent (null unparents).";
		t.parameters = {{"type", "object"},
						{"properties", {{"entity", integer}, {"parent", parent}}},
						{"required", json::array({"entity", "parent"})}};
		t.fn = toolParentEntity;
		chat.addTool(std::move(t));
	}

	{
		rigkit::LlmToolDef t;
		t.name = "rig_delete_entity";
		t.description = "Delete entity by id (asks Allow).";
		t.needsConfirm = true;
		t.parameters = {{"type", "object"},
						{"properties", {{"entity", integer}}},
						{"required", json::array({"entity"})}};
		t.fn = toolDeleteEntity;
		chat.addTool(std::move(t));
	}

	if (project) {
		rigkit::LlmToolDef exp;
		exp.name = "rig_export_document";
		exp.description = "Return the live scene as .rig JSON.";
		exp.parameters = {{"type", "object"}, {"properties", json::object()}};
		exp.fn = [project](rigkit::MEcs& ecs, const json&, std::string& err) -> std::string {
			std::string doc;
			if (!project->serializer().saveToString(ecs, doc)) {
				err = "failed to serialize .rig document";
				return {};
			}
			return doc;
		};
		chat.addTool(std::move(exp));

		rigkit::LlmToolDef save;
		save.name = "rig_save_document";
		save.description = "Save the live scene as a .rig file in workspace (asks Allow).";
		save.needsConfirm = true;
		save.parameters = {{"type", "object"},
						   {"properties", {{"path", str}}},
						   {"required", json::array({"path"})}};
		save.fn = [project, workspaceRoot = std::move(workspaceRoot)](
					  rigkit::MEcs& ecs, const json& args, std::string& err) -> std::string {
			namespace fs = std::filesystem;
			const std::string rel = args.value("path", "");
			if (rel.empty()) {
				err = "path is required";
				return {};
			}
			const std::string root = workspaceRoot ? workspaceRoot() : std::string();
			const fs::path full =
				fs::path(rel).is_absolute() ? fs::path(rel) : (fs::path(root) / rel);
			const std::string target = project->documentPath(full.string());
			if (!root.empty() && !rigkit::llmPathUnderRoot(root, target)) {
				err = "path must stay inside workspace: " + root;
				return {};
			}
			std::error_code ec;
			fs::create_directories(fs::path(target).parent_path(), ec);
			if (!project->serializer().save(ecs, target)) {
				err = "failed to write " + target;
				return {};
			}
			return json{{"saved", target}}.dump();
		};
		chat.addTool(std::move(save));
	}
}

bool runRigWorksToolsSmoke(rigkit::MEcs& ecs, rigkit::rigProject& project) {
	std::string err;
	const std::string groupRes =
		toolCreateGroup(ecs, json{{"name", "smoke-group"}, {"x", 400.f}, {"y", 200.f}}, err);
	if (groupRes.empty()) {
		spdlog::error("example-rigworks smoke: create_group failed: {}", err);
		return false;
	}
	const long long groupId = json::parse(groupRes)["entity"].get<long long>();

	const std::string rectRes = toolCreateRect(ecs,
											   json{{"name", "smoke-rect"},
													{"x", 20.f},
													{"y", 10.f},
													{"width", 100.f},
													{"height", 60.f},
													{"fill", json::array({0.2f, 0.6f, 0.95f})},
													{"parent", groupId}},
											   err);
	if (rectRes.empty()) {
		spdlog::error("example-rigworks smoke: create_rect failed: {}", err);
		return false;
	}

	const std::string starRes = toolCreateStar(ecs,
											   json{{"name", "smoke-star"},
													{"x", 600.f},
													{"y", 260.f},
													{"radius", 48.f},
													{"innerRadius", 22.f},
													{"points", 5},
													{"fill", json::array({0.95f, 0.8f, 0.25f})}},
											   err);
	if (starRes.empty()) {
		spdlog::error("example-rigworks smoke: create_star failed: {}", err);
		return false;
	}

	std::string doc;
	if (!project.serializer().saveToString(ecs, doc)) {
		spdlog::error("example-rigworks smoke: saveToString failed");
		return false;
	}
	const bool ok = doc.find("rig.geometry.rectangle") != std::string::npos &&
					doc.find("rig.geometry.star") != std::string::npos &&
					doc.find("rig.spatial.relationship") != std::string::npos;
	if (!ok) {
		spdlog::error("example-rigworks smoke: exported .rig missing expected schema ids");
		return false;
	}
	spdlog::info("example-rigworks --smoke ok ({} bytes of .rig JSON)", doc.size());
	return true;
}
