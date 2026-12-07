#pragma once

#include <functional>
#include <memory>
#include <string>

namespace rigkit {
class LlmChat;
class MEcs;
class rigProject;
} // namespace rigkit

/**
 * @brief System prompt introducing RigWorks POD composition, canvas coordinates, and the scene
 * tools.
 * @details Pass to `LlmChat::setSystemPrompt`. Does not register the tools themselves (see
 * `registerRigWorksTools`).
 */
const char* rigWorksSystemPrompt();

/**
 * @brief Register RigWorks entity creation, hierarchy, ECS inspection, and `.rig` export tools.
 * @details Creation tools write POD components through `rig::make*` creators so `rigSystems`
 * renders them immediately. Destructive operations (`rig_delete_entity`, `ecs_set_property`,
 * `rig_save_document`) require Allow/Deny confirmation in the chat panel.
 */
void registerRigWorksTools(rigkit::LlmChat& chat, std::shared_ptr<rigkit::rigProject> project,
						   std::function<std::string()> workspaceRoot);

/**
 * @brief Headless self-test: creates entities via the tool handlers and checks `.rig` JSON emit.
 * @return true when all entities and expected `rig.*` schema ids serialize cleanly.
 */
bool runRigWorksToolsSmoke(rigkit::MEcs& ecs, rigkit::rigProject& project);
