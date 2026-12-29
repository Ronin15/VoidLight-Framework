/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE HudControllerTests
#include <boost/test/unit_test.hpp>

#include "controllers/ui/HudController.hpp"
#include "collisions/CollisionInfo.hpp"
#include "entities/Player.hpp"
#include "events/EntityEvents.hpp"
#include "events/ResourceChangeEvent.hpp"
#include "managers/AIManager.hpp"
#include "managers/CollisionManager.hpp"
#include "managers/EntityDataManager.hpp"
#include "managers/EventManager.hpp"
#include "managers/GameTimeManager.hpp"
#include "managers/PathfinderManager.hpp"
#include "managers/ProjectileManager.hpp"
#include "managers/ResourceTemplateManager.hpp"
#include "managers/UIManager.hpp"
#include "managers/WorldManager.hpp"
#include "managers/WorldResourceManager.hpp"
#include "world/NpcSpawn.hpp"
#include "world/WorldData.hpp"
#include "../events/EventManagerTestAccess.hpp"
#include <format>
#include <string>
#include <vector>

class HudControllerFixture {
public:
    HudControllerFixture() {
        EventManagerTestAccess::reset();
        BOOST_REQUIRE(EventManager::Instance().init());
        BOOST_REQUIRE(GameTimeManager::Instance().init(12.0f, 1.0f));
        BOOST_REQUIRE(ResourceTemplateManager::Instance().init());
        BOOST_REQUIRE(EntityDataManager::Instance().init());
        BOOST_REQUIRE(UIManager::Instance().init());
        BOOST_REQUIRE(ProjectileManager::Instance().init());
    }

    ~HudControllerFixture() {
        ProjectileManager::Instance().clean();
        UIManager::Instance().prepareForStateTransition();
        EntityDataManager::Instance().clean();
        ResourceTemplateManager::Instance().clean();
        EventManager::Instance().clean();
    }

protected:
    std::shared_ptr<Player> createPlayer(const Vector2D& pos = Vector2D(100.0f, 100.0f)) {
        auto player = std::make_shared<Player>();
        player->setPosition(pos);
        return player;
    }

    EntityHandle createNPCTarget(const Vector2D& pos = Vector2D(200.0f, 100.0f)) {
        return EntityDataManager::Instance().createNPCWithRaceClass(pos, "Human", "Guard");
    }

    void dispatchDamage(EntityHandle source, EntityHandle target, float damage) {
        auto& eventMgr = EventManager::Instance();
        auto damageEvent = eventMgr.acquireDamageEvent();
        damageEvent->configure(source, target, damage, Vector2D(10.0f, 0.0f));
        eventMgr.dispatchEvent(damageEvent, EventManager::DispatchMode::Immediate);
    }

    void handleProjectileCollision(const VoidLight::CollisionInfo& info) {
        ProjectileManager::Instance().handleProjectileCollision(info);
    }
};

bool sameColor(const SDL_Color& color, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return color.r == r && color.g == g && color.b == b && color.a == a;
}

bool sameRect(const UIRect& lhs, const UIRect& rhs) {
    return lhs.x == rhs.x &&
        lhs.y == rhs.y &&
        lhs.width == rhs.width &&
        lhs.height == rhs.height;
}

Vector2D tilePosition(int tileX, int tileY) {
    return Vector2D(
        static_cast<float>(tileX) * VoidLight::TILE_SIZE,
        static_cast<float>(tileY) * VoidLight::TILE_SIZE);
}

int countVisibleMinimapMarks() {
    auto& ui = UIManager::Instance();
    int visible = 0;
    for (int index = 0; index < HudController::MINIMAP_MARK_COUNT; ++index) {
        if (ui.isComponentVisible(std::string(HudController::minimapMarkId(index)))) {
            ++visible;
        }
    }
    return visible;
}

std::string firstVisibleMinimapMarkId() {
    auto& ui = UIManager::Instance();
    for (int index = 0; index < HudController::MINIMAP_MARK_COUNT; ++index) {
        const std::string id(HudController::minimapMarkId(index));
        if (ui.isComponentVisible(id)) {
            return id;
        }
    }
    return {};
}

BOOST_FIXTURE_TEST_SUITE(HudControllerTests, HudControllerFixture)

BOOST_AUTO_TEST_CASE(TestControllerNameAndInitialState) {
    HudController controller(nullptr);

    BOOST_CHECK_EQUAL(controller.getName(), "HudController");
    controller.initializeActionHUD();
    auto& ui = UIManager::Instance();
    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_NAME_ID)));
    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_HP_LABEL_ID)));
    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_HEALTH_BAR_ID)));
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::TARGET_NAME_ID)), "");
    BOOST_CHECK_EQUAL(ui.getValue(std::string(HudController::TARGET_HEALTH_BAR_ID)), 0.0f);
}

BOOST_AUTO_TEST_CASE(TestPlayerMeleeHitSetsTargetState) {
    auto player = createPlayer();
    EntityHandle playerHandle = player->getHandle();
    EntityHandle target = createNPCTarget();
    HudController controller(player);
    controller.subscribe();
    controller.initializeActionHUD();

    dispatchDamage(playerHandle, target, 25.0f);
    controller.update(0.0f);

    const auto& charData = EntityDataManager::Instance().getCharacterData(target);
    const float expectedPercent = (charData.health / charData.maxHealth) * 100.0f;
    auto& ui = UIManager::Instance();
    BOOST_REQUIRE(ui.isComponentVisible(std::string(HudController::TARGET_NAME_ID)));
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::TARGET_NAME_ID)), "Human Guard");
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::TARGET_HEALTH_BAR_ID)),
        expectedPercent, 0.01f);
}

BOOST_AUTO_TEST_CASE(TestPlayerProjectileHitSetsTargetState) {
    auto& edm = EntityDataManager::Instance();

    auto player = createPlayer();
    EntityHandle playerHandle = player->getHandle();
    EntityHandle target = createNPCTarget();
    HudController controller(player);
    controller.subscribe();
    controller.initializeActionHUD();

    EntityHandle projectile = edm.createProjectile(
        Vector2D(190.0f, 100.0f), Vector2D(220.0f, 0.0f), playerHandle, 30.0f, 5.0f);
    const size_t projectileIdx = edm.getIndex(projectile);
    const size_t targetIdx = edm.getIndex(target);
    BOOST_REQUIRE_NE(projectileIdx, SIZE_MAX);
    BOOST_REQUIRE_NE(targetIdx, SIZE_MAX);

    VoidLight::CollisionInfo info{};
    info.indexA = projectileIdx;
    info.indexB = targetIdx;
    info.normal = Vector2D(1.0f, 0.0f);
    info.penetration = 1.0f;
    info.isMovableMovable = true;

    handleProjectileCollision(info);
    EventManager::Instance().update();
    controller.update(0.0f);

    const auto& targetCharData = EntityDataManager::Instance().getCharacterData(target);
    const float expectedPct = (targetCharData.health / targetCharData.maxHealth) * 100.0f;
    auto& ui = UIManager::Instance();
    BOOST_REQUIRE(ui.isComponentVisible(std::string(HudController::TARGET_NAME_ID)));
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::TARGET_NAME_ID)), "Human Guard");
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::TARGET_HEALTH_BAR_ID)),
        expectedPct, 0.01f);
}

BOOST_AUTO_TEST_CASE(TestNPCDamageToPlayerDoesNotSetTarget) {
    auto player = createPlayer();
    EntityHandle playerHandle = player->getHandle();
    EntityHandle npc = createNPCTarget();
    HudController controller(player);
    controller.subscribe();

    controller.initializeActionHUD();
    dispatchDamage(npc, playerHandle, 12.0f);
    controller.update(0.0f);

    auto& ui = UIManager::Instance();
    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_NAME_ID)));
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::TARGET_NAME_ID)), "");
}

BOOST_AUTO_TEST_CASE(TestLethalHitClearsTargetState) {
    auto player = createPlayer();
    EntityHandle playerHandle = player->getHandle();
    EntityHandle target = createNPCTarget();
    HudController controller(player);
    controller.subscribe();

    controller.initializeActionHUD();
    dispatchDamage(playerHandle, target, 500.0f);
    controller.update(0.0f);

    auto& ui = UIManager::Instance();
    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_NAME_ID)));
    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_HEALTH_BAR_ID)));
    BOOST_CHECK_EQUAL(ui.getValue(std::string(HudController::TARGET_HEALTH_BAR_ID)), 0.0f);
}

BOOST_AUTO_TEST_CASE(TestTimerExpiryClearsTargetState) {
    auto player = createPlayer();
    EntityHandle playerHandle = player->getHandle();
    EntityHandle target = createNPCTarget();
    HudController controller(player);
    controller.subscribe();
    controller.initializeActionHUD();

    dispatchDamage(playerHandle, target, 10.0f);
    controller.update(0.0f);
    auto& ui = UIManager::Instance();
    BOOST_REQUIRE(ui.isComponentVisible(std::string(HudController::TARGET_NAME_ID)));

    controller.update(HudController::TARGET_DISPLAY_DURATION + 0.01f);

    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_NAME_ID)));
    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_HEALTH_BAR_ID)));
}

BOOST_AUTO_TEST_CASE(TestHotbarAssignmentUpdatesSlotIconAndCount) {
    auto player = createPlayer();
    player->initializeInventory();
    auto potionHandle = ResourceTemplateManager::Instance().getHandleById("health_potion");
    BOOST_REQUIRE(potionHandle.isValid());
    BOOST_REQUIRE_EQUAL(player->getInventoryQuantity(potionHandle), 3);

    HudController controller(player);
    controller.initializeHotbarUI();

    BOOST_REQUIRE(controller.assignHotbarItem(0, potionHandle));

    auto& ui = UIManager::Instance();
    BOOST_CHECK(controller.getHotbarItem(0) == potionHandle);
    BOOST_CHECK_EQUAL(ui.getTexture("hotbar_icon_0"), "atlas");
    BOOST_CHECK_EQUAL(ui.getText("hotbar_count_0"), "3");
}

BOOST_AUTO_TEST_CASE(TestHotbarAssignmentUsesExplicitNonAtlasIconTexture) {
    auto player = createPlayer();
    player->initializeInventory();
    auto bowHandle = ResourceTemplateManager::Instance().getHandleById("bow");
    BOOST_REQUIRE(bowHandle.isValid());
    BOOST_REQUIRE(player->addToInventory(bowHandle, 1));

    HudController controller(player);
    controller.initializeHotbarUI();

    BOOST_REQUIRE(controller.assignHotbarItem(0, bowHandle));

    auto& ui = UIManager::Instance();
    BOOST_CHECK(controller.getHotbarItem(0) == bowHandle);
    BOOST_CHECK_EQUAL(ui.getTexture("hotbar_icon_0"), "bow_icon");
    BOOST_CHECK(sameRect(ui.getImageSourceRect("hotbar_icon_0"), UIRect{}));
    BOOST_CHECK_EQUAL(ui.getText("hotbar_count_0"), "1");
}

BOOST_AUTO_TEST_CASE(TestHotbarSelectingWeaponEquipsIt) {
    auto player = createPlayer();
    player->initializeInventory();
    auto daggerHandle = ResourceTemplateManager::Instance().getHandleById("dagger");
    BOOST_REQUIRE(daggerHandle.isValid());
    BOOST_REQUIRE(player->addToInventory(daggerHandle, 1));

    HudController controller(player);
    controller.initializeHotbarUI();

    BOOST_REQUIRE(controller.assignHotbarItem(0, daggerHandle));
    BOOST_REQUIRE(controller.activateSelectedHotbarItem());

    BOOST_CHECK(player->getEquippedItem("weapon") == daggerHandle);
    BOOST_CHECK_EQUAL(player->getInventoryQuantity(daggerHandle), 0);
    BOOST_CHECK_EQUAL(UIManager::Instance().getText("hotbar_count_0"), "1");
    BOOST_CHECK(controller.activateSelectedHotbarItem());
    BOOST_CHECK(player->getEquippedItem("weapon") == daggerHandle);
    BOOST_CHECK_EQUAL(UIManager::Instance().getText("hotbar_count_0"), "1");
}

BOOST_AUTO_TEST_CASE(TestHotbarSelectingConsumableConsumesIt) {
    auto player = createPlayer();
    player->initializeInventory();
    auto potionHandle = ResourceTemplateManager::Instance().getHandleById("health_potion");
    BOOST_REQUIRE(potionHandle.isValid());
    BOOST_REQUIRE_EQUAL(player->getInventoryQuantity(potionHandle), 3);
    player->takeDamage(30.0f);
    const float healthBefore = player->getHealth();

    bool resourceEventSeen = false;
    EventManager::Instance().registerHandler(
        EventTypeId::ResourceChange,
        [&](const EventData& data) {
            const auto* event =
                dynamic_cast<const ResourceChangeEvent*>(data.event.get());
            if (!event || event->getResourceHandle() != potionHandle) {
                return;
            }
            resourceEventSeen = true;
            BOOST_CHECK_EQUAL(event->getOldQuantity(), 3);
            BOOST_CHECK_EQUAL(event->getNewQuantity(), 2);
            BOOST_CHECK_EQUAL(event->getChangeReason(), "player_action");
        });

    HudController controller(player);
    controller.initializeHotbarUI();

    BOOST_REQUIRE(controller.assignHotbarItem(0, potionHandle));
    BOOST_REQUIRE(controller.activateSelectedHotbarItem());
    EventManager::Instance().update();

    BOOST_CHECK_GT(player->getHealth(), healthBefore);
    BOOST_CHECK_EQUAL(player->getInventoryQuantity(potionHandle), 2);
    BOOST_CHECK_EQUAL(UIManager::Instance().getText("hotbar_count_0"), "2");
    BOOST_CHECK(resourceEventSeen);
}

BOOST_AUTO_TEST_CASE(TestHotbarReassigningSameItemMovesAssignment) {
    auto player = createPlayer();
    player->initializeInventory();
    auto potionHandle = ResourceTemplateManager::Instance().getHandleById("health_potion");
    BOOST_REQUIRE(potionHandle.isValid());
    BOOST_REQUIRE_EQUAL(player->getInventoryQuantity(potionHandle), 3);

    HudController controller(player);
    controller.initializeHotbarUI();

    BOOST_REQUIRE(controller.assignHotbarItem(0, potionHandle));
    BOOST_REQUIRE(controller.assignHotbarItem(4, potionHandle));

    auto& ui = UIManager::Instance();
    BOOST_CHECK(!controller.getHotbarItem(0).isValid());
    BOOST_CHECK(controller.getHotbarItem(4) == potionHandle);
    BOOST_CHECK_EQUAL(ui.getTexture("hotbar_icon_0"), "");
    BOOST_CHECK_EQUAL(ui.getText("hotbar_count_0"), "");
    BOOST_CHECK_EQUAL(ui.getTexture("hotbar_icon_4"), "atlas");
    BOOST_CHECK_EQUAL(ui.getText("hotbar_count_4"), "3");
}

BOOST_AUTO_TEST_CASE(TestHotbarMoveSwapsOccupiedSlotsAndMovesToEmptySlot) {
    auto player = createPlayer();
    player->initializeInventory();
    auto potionHandle = ResourceTemplateManager::Instance().getHandleById("health_potion");
    auto manaHandle = ResourceTemplateManager::Instance().getHandleById("mana_elixir");
    BOOST_REQUIRE(potionHandle.isValid());
    BOOST_REQUIRE(manaHandle.isValid());
    BOOST_REQUIRE_EQUAL(player->getInventoryQuantity(potionHandle), 3);
    BOOST_REQUIRE(player->addToInventory(manaHandle, 2));

    HudController controller(player);
    controller.initializeHotbarUI();

    BOOST_REQUIRE(controller.assignHotbarItem(0, potionHandle));
    BOOST_REQUIRE(controller.assignHotbarItem(4, manaHandle));
    BOOST_REQUIRE(controller.moveHotbarItem(0, 4));

    auto& ui = UIManager::Instance();
    BOOST_CHECK(controller.getHotbarItem(0) == manaHandle);
    BOOST_CHECK(controller.getHotbarItem(4) == potionHandle);
    BOOST_CHECK_EQUAL(ui.getText("hotbar_count_0"), "2");
    BOOST_CHECK_EQUAL(ui.getText("hotbar_count_4"), "3");

    BOOST_REQUIRE(controller.moveHotbarItem(4, 1));
    BOOST_CHECK(!controller.getHotbarItem(4).isValid());
    BOOST_CHECK(controller.getHotbarItem(1) == potionHandle);
    BOOST_CHECK_EQUAL(ui.getText("hotbar_count_4"), "");
    BOOST_CHECK_EQUAL(ui.getText("hotbar_count_1"), "3");
}

BOOST_AUTO_TEST_CASE(TestHotbarMoveRejectsInvalidSlotsAndEmptySource) {
    auto player = createPlayer();
    player->initializeInventory();
    auto potionHandle = ResourceTemplateManager::Instance().getHandleById("health_potion");
    BOOST_REQUIRE(potionHandle.isValid());
    BOOST_REQUIRE_EQUAL(player->getInventoryQuantity(potionHandle), 3);

    HudController controller(player);
    controller.initializeHotbarUI();
    BOOST_REQUIRE(controller.assignHotbarItem(0, potionHandle));

    BOOST_CHECK(!controller.moveHotbarItem(8, 1));
    BOOST_CHECK(!controller.moveHotbarItem(0, HudController::HOTBAR_SLOT_COUNT));
    BOOST_CHECK(controller.getHotbarItem(0) == potionHandle);
    BOOST_CHECK(!controller.getHotbarItem(1).isValid());
}

BOOST_AUTO_TEST_CASE(TestActionHUDCreatesExpectedWidgets) {
    auto player = createPlayer();
    HudController controller(player);
    controller.initializeActionHUD();

    auto& ui = UIManager::Instance();
    BOOST_CHECK(ui.hasComponent(std::string(HudController::HEALTH_LABEL_ID)));
    BOOST_CHECK(ui.hasComponent(std::string(HudController::HEALTH_BAR_ID)));
    BOOST_CHECK(ui.hasComponent(std::string(HudController::STAMINA_LABEL_ID)));
    BOOST_CHECK(ui.hasComponent(std::string(HudController::STAMINA_BAR_ID)));
    BOOST_CHECK(ui.hasComponent(std::string(HudController::TARGET_NAME_ID)));
    BOOST_CHECK(ui.hasComponent(std::string(HudController::TARGET_HP_LABEL_ID)));
    BOOST_CHECK(ui.hasComponent(std::string(HudController::TARGET_HEALTH_BAR_ID)));
    BOOST_CHECK(ui.hasComponent(std::string(HudController::HARVEST_LABEL_ID)));
    BOOST_CHECK(ui.hasComponent(std::string(HudController::HARVEST_BAR_ID)));
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::HEALTH_LABEL_ID)), "HP");
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::STAMINA_LABEL_ID)), "SP");
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::HARVEST_LABEL_ID)), "Harvest");
    BOOST_CHECK(!ui.hasComponent(HudController::hotbarSlotId(0)));
}

BOOST_AUTO_TEST_CASE(TestActionHUDWritesPlayerVitalsAsPercent) {
    auto player = createPlayer();
    player->setMaxHealth(200.0f);
    player->setMaxStamina(200.0f);

    HudController controller(player);
    controller.initializeActionHUD();
    controller.update(0.0f);

    auto& ui = UIManager::Instance();
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::HEALTH_BAR_ID)), 50.0f, 0.01f);
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::STAMINA_BAR_ID)), 50.0f, 0.01f);

    player->takeDamage(50.0f);
    player->consumeStamina(50.0f);
    controller.update(0.0f);

    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::HEALTH_BAR_ID)), 25.0f, 0.01f);
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::STAMINA_BAR_ID)), 25.0f, 0.01f);
}

BOOST_AUTO_TEST_CASE(TestActionHUDTargetWidgetsFollowTargetState) {
    auto player = createPlayer();
    EntityHandle playerHandle = player->getHandle();
    EntityHandle target = createNPCTarget();
    HudController controller(player);
    controller.subscribe();
    controller.initializeActionHUD();

    dispatchDamage(playerHandle, target, 25.0f);
    controller.update(0.0f);

    auto& ui = UIManager::Instance();
    const auto& charData = EntityDataManager::Instance().getCharacterData(target);
    const float expectedPercent = (charData.health / charData.maxHealth) * 100.0f;
    BOOST_REQUIRE(ui.isComponentVisible(std::string(HudController::TARGET_NAME_ID)));
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::TARGET_NAME_ID)), "Human Guard");
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::TARGET_HEALTH_BAR_ID)),
        expectedPercent, 0.01f);

    controller.update(HudController::TARGET_DISPLAY_DURATION + 0.01f);

    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_NAME_ID)));
    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::TARGET_HEALTH_BAR_ID)));
}

BOOST_AUTO_TEST_CASE(TestSetVisibleHidesAndRestoresActionHUDWithoutForceShowingTarget) {
    auto player = createPlayer();
    HudController controller(player);
    controller.initializeActionHUD();
    controller.update(0.0f);

    auto& ui = UIManager::Instance();
    const float fullHealthPct = ui.getValue(std::string(HudController::HEALTH_BAR_ID));
    BOOST_CHECK_CLOSE(fullHealthPct, 100.0f, 0.01f);
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::TARGET_NAME_ID)), "");

    controller.setVisible(false);
    player->takeDamage(40.0f);
    controller.update(0.0f);
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::HEALTH_BAR_ID)), fullHealthPct, 0.01f);

    controller.setVisible(true);
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::TARGET_NAME_ID)), "");
    controller.update(0.0f);
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::HEALTH_BAR_ID)), 60.0f, 0.01f);
    BOOST_CHECK_EQUAL(ui.getText(std::string(HudController::TARGET_NAME_ID)), "");
}

BOOST_AUTO_TEST_CASE(TestHarvestProgressShowsAndHidesWidget) {
    auto player = createPlayer();
    HudController controller(player);
    controller.initializeActionHUD();

    auto& ui = UIManager::Instance();
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::HARVEST_BAR_ID)), 0.0f, 0.01f);

    controller.setHarvestProgress(true, 0.4f);
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::HARVEST_BAR_ID)), 0.4f, 0.01f);

    controller.setHarvestProgress(false, 0.0f);
    controller.setHarvestProgress(true, 0.9f);
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::HARVEST_BAR_ID)), 0.9f, 0.01f);

    controller.setVisible(false);
    controller.setHarvestProgress(true, 0.25f);
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::HARVEST_BAR_ID)), 0.9f, 0.01f);

    controller.setVisible(true);
    BOOST_CHECK_CLOSE(ui.getValue(std::string(HudController::HARVEST_BAR_ID)), 0.25f, 0.01f);

    controller.setHarvestProgress(false, 0.0f);
}

BOOST_AUTO_TEST_CASE(TestHotbarRemainsOptionalWhenOnlyActionHUDInitialized) {
    auto player = createPlayer();
    HudController controller(player);
    controller.initializeActionHUD();

    auto& ui = UIManager::Instance();
    BOOST_CHECK(ui.hasComponent(std::string(HudController::HEALTH_BAR_ID)));
    BOOST_CHECK(!ui.hasComponent(HudController::hotbarSlotId(0)));

    controller.initializeHotbarUI();
    BOOST_CHECK(ui.hasComponent(HudController::hotbarSlotId(0)));
}

BOOST_AUTO_TEST_CASE(TestMinimapWidgetsAndPauseVisibility) {
    UIManager::Instance().onWindowResize(1920, 1080);
    BOOST_CHECK_CLOSE(UIManager::Instance().getGlobalScale(), 1.0f, 0.01f);

    auto player = createPlayer(Vector2D(0.0f, 0.0f));
    HudController controller(player);
    controller.setVisible(false);
    controller.initializeMinimap();
    controller.initializeMinimap();

    auto& ui = UIManager::Instance();
    BOOST_CHECK(HudController::minimapCellId(-1).empty());
    BOOST_CHECK(HudController::minimapCellId(HudController::MINIMAP_CELL_COUNT).empty());
    BOOST_CHECK(HudController::minimapDotId(-1).empty());
    BOOST_CHECK(HudController::minimapDotId(HudController::MINIMAP_DOT_COUNT).empty());
    BOOST_CHECK(HudController::minimapMarkId(-1).empty());
    BOOST_CHECK(HudController::minimapMarkId(HudController::MINIMAP_MARK_COUNT).empty());
    BOOST_CHECK(HudController::minimapCellId(0) == "hud_minimap_cell_00");
    BOOST_CHECK(HudController::minimapCellId(80) == "hud_minimap_cell_80");
    BOOST_CHECK(HudController::minimapDotId(0) == "hud_minimap_dot_00");
    BOOST_CHECK(HudController::minimapDotId(15) == "hud_minimap_dot_15");
    BOOST_CHECK(HudController::minimapMarkId(0) == "hud_minimap_mark_000");
    BOOST_CHECK(HudController::minimapMarkId(255) == "hud_minimap_mark_255");

    const std::string panelId(HudController::MINIMAP_PANEL_ID);
    const std::string playerId(HudController::MINIMAP_PLAYER_ID);
    const std::string cellId(HudController::minimapCellId(0));
    const std::string dotId(HudController::minimapDotId(0));
    const std::string markId(HudController::minimapMarkId(0));
    BOOST_REQUIRE(ui.hasComponent(panelId));
    BOOST_REQUIRE(ui.hasComponent(playerId));
    BOOST_REQUIRE(ui.hasComponent(cellId));
    BOOST_REQUIRE(ui.hasComponent(std::string(HudController::minimapCellId(80))));
    BOOST_REQUIRE(ui.hasComponent(dotId));
    BOOST_REQUIRE(ui.hasComponent(std::string(HudController::minimapDotId(15))));
    BOOST_REQUIRE(ui.hasComponent(markId));
    BOOST_REQUIRE(ui.hasComponent(std::string(HudController::minimapMarkId(255))));
    BOOST_CHECK(!ui.isComponentVisible(panelId));
    BOOST_CHECK(!ui.isComponentVisible(cellId));
    BOOST_CHECK(!ui.isComponentVisible(playerId));
    BOOST_CHECK(!ui.isComponentVisible(markId));

    controller.setVisible(true);
    const UIRect panel = ui.getBounds(panelId);
    BOOST_CHECK(ui.isComponentVisible(panelId));
    BOOST_CHECK(ui.isComponentVisible(cellId));
    BOOST_CHECK(ui.isComponentVisible(playerId));
    BOOST_CHECK(!ui.isComponentVisible(dotId));
    BOOST_CHECK(!ui.isComponentVisible(markId));
    BOOST_CHECK_EQUAL(panel.width, 144);
    BOOST_CHECK_EQUAL(panel.height, 144);
    BOOST_CHECK_EQUAL(panel.x, 1920 - 144 - 12);
    BOOST_CHECK_EQUAL(panel.y, UIConstants::STATUS_BAR_HEIGHT + 12);
    const UIRect cell = ui.getBounds(cellId);
    BOOST_CHECK_EQUAL(cell.width, 16);
    BOOST_CHECK_EQUAL(cell.height, 16);
    BOOST_CHECK_EQUAL(cell.x, panel.x);
    BOOST_CHECK_EQUAL(cell.y, panel.y);
    const UIRect marker = ui.getBounds(playerId);
    BOOST_CHECK_EQUAL(marker.width, 4);
    BOOST_CHECK_EQUAL(marker.height, 4);
    const UIStyle panelStyle = ui.getComponentStyle(panelId);
    BOOST_CHECK(sameColor(panelStyle.backgroundColor, 8, 10, 16, 220));
    BOOST_CHECK(sameColor(panelStyle.borderColor, 160, 160, 160, 255));
    BOOST_CHECK_EQUAL(panelStyle.borderWidth, 1);
    BOOST_CHECK(!panelStyle.highlightOnMouseHover);
    const UIStyle cellStyle = ui.getComponentStyle(cellId);
    BOOST_CHECK(sameColor(cellStyle.backgroundColor, 18, 22, 32, 255));
    BOOST_CHECK_EQUAL(cellStyle.borderWidth, 0);
    BOOST_CHECK(sameColor(cellStyle.hoverColor, 18, 22, 32, 255));

    controller.setVisible(false);
    BOOST_CHECK(!ui.isComponentVisible(panelId));
    BOOST_CHECK(!ui.isComponentVisible(cellId));
    BOOST_CHECK(!ui.isComponentVisible(playerId));
    BOOST_CHECK(!ui.isComponentVisible(markId));

    controller.setVisible(true);
    BOOST_CHECK(ui.isComponentVisible(panelId));
    BOOST_CHECK(ui.isComponentVisible(cellId));
    BOOST_CHECK(!ui.isComponentVisible(dotId));
    BOOST_CHECK(!ui.isComponentVisible(markId));
}

BOOST_AUTO_TEST_CASE(TestMinimapMarkerTracksPlayerTile) {
    UIManager::Instance().onWindowResize(1920, 1080);
    auto player = createPlayer(Vector2D(0.0f, 0.0f));
    HudController controller(player);
    controller.initializeMinimap();
    controller.update(0.0f);

    auto& ui = UIManager::Instance();
    const std::string playerId(HudController::MINIMAP_PLAYER_ID);
    const UIRect start = ui.getBounds(playerId);
    BOOST_CHECK_EQUAL(start.width, 4);
    BOOST_CHECK_EQUAL(start.height, 4);

    int unexplored = 0;
    for (int index = 0; index < HudController::MINIMAP_CELL_COUNT; ++index) {
        const std::string cellId(HudController::minimapCellId(index));
        BOOST_REQUIRE(ui.isComponentVisible(cellId));
        const SDL_Color color = ui.getComponentStyle(cellId).backgroundColor;
        if (sameColor(color, 18, 22, 32, 255)) {
            ++unexplored;
        }
    }
    BOOST_CHECK_EQUAL(unexplored, HudController::MINIMAP_CELL_COUNT);

    player->setPosition(Vector2D(VoidLight::TILE_SIZE, 0.0f));
    controller.update(0.0f);
    const UIRect moved = ui.getBounds(playerId);
    BOOST_CHECK_EQUAL(moved.x, start.x + 2);
    BOOST_CHECK_EQUAL(moved.y, start.y);
    BOOST_CHECK_EQUAL(moved.width, 4);
    BOOST_CHECK_EQUAL(moved.height, 4);
}

BOOST_AUTO_TEST_CASE(TestMinimapExploredCellDiffersAndSettlementDotColors) {
    struct MinimapWorldEnv {
        bool aiReady{false};

        MinimapWorldEnv() {
            BOOST_REQUIRE(WorldResourceManager::Instance().init());
            BOOST_REQUIRE(WorldManager::Instance().init());
        }

        void initAI() {
            BOOST_REQUIRE(CollisionManager::Instance().init());
            BOOST_REQUIRE(PathfinderManager::Instance().init());
            BOOST_REQUIRE(AIManager::Instance().init());
            aiReady = true;
        }

        ~MinimapWorldEnv() {
            if (aiReady) {
                AIManager::Instance().clean();
                PathfinderManager::Instance().clean();
                CollisionManager::Instance().clean();
            }
            WorldManager::Instance().unloadWorld();
            WorldManager::Instance().clean();
            WorldResourceManager::Instance().clean();
        }
    } env;

    VoidLight::WorldGenerationConfig config;
    config.width = 128;
    config.height = 128;
    config.elevationFrequency = 0.1f;
    config.humidityFrequency = 0.1f;
    config.waterLevel = 0.3f;
    config.mountainLevel = 0.7f;
    config.populate = false;

    std::vector<VoidLight::SettlementRecord> settlements;
    for (int seed = 1; seed <= 12 && settlements.empty(); ++seed) {
        config.seed = seed;
        BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(config));
        settlements = WorldManager::Instance().getSettlements();
        if (settlements.empty()) {
            WorldManager::Instance().unloadWorld();
        }
    }
    BOOST_REQUIRE(!settlements.empty());

    UIManager::Instance().onWindowResize(1920, 1080);
    const auto& home = settlements.front();
    auto player = createPlayer(Vector2D(
        static_cast<float>(home.centerTileX) * VoidLight::TILE_SIZE,
        static_cast<float>(home.centerTileY) * VoidLight::TILE_SIZE));
    HudController controller(player);
    BOOST_REQUIRE(WorldManager::Instance().markPlayerDiscovery(
        home.centerTileX, home.centerTileY));
    controller.initializeMinimap();
    controller.update(0.0f);

    auto& ui = UIManager::Instance();
    int explored = 0;
    int unexplored = 0;
    for (int index = 0; index < HudController::MINIMAP_CELL_COUNT; ++index) {
        const std::string cellId(HudController::minimapCellId(index));
        if (!ui.isComponentVisible(cellId)) {
            continue;
        }
        const SDL_Color color = ui.getComponentStyle(cellId).backgroundColor;
        if (sameColor(color, 78, 120, 72, 255)) {
            ++explored;
        } else if (sameColor(color, 18, 22, 32, 255)) {
            ++unexplored;
        }
    }
    BOOST_CHECK(explored > 0);
    BOOST_CHECK(unexplored > 0);

    auto countVisibleDots = [&](uint8_t r, uint8_t g, uint8_t b) {
        int visible = 0;
        for (int index = 0; index < HudController::MINIMAP_DOT_COUNT; ++index) {
            const std::string dotId(HudController::minimapDotId(index));
            if (!ui.isComponentVisible(dotId)) {
                continue;
            }
            ++visible;
            BOOST_CHECK(sameColor(ui.getComponentStyle(dotId).backgroundColor, r, g, b, 255));
        }
        return visible;
    };

    BOOST_CHECK(countVisibleDots(220, 200, 70) >= 1);

    env.initAI();
    AIManager::Instance().setPlayerHandle(player->getHandle());
    AIManager::Instance().adjustPlayerStanding(player->getHandle(), home.faction, 50);
    controller.update(0.0f);
    BOOST_CHECK(countVisibleDots(70, 170, 90) >= 1);

    AIManager::Instance().adjustPlayerStanding(player->getHandle(), home.faction, -100);
    controller.update(0.0f);
    BOOST_CHECK(countVisibleDots(200, 60, 60) >= 1);
}

BOOST_AUTO_TEST_CASE(TestHiddenHudReadsOwnerMarkedDiscovery) {
    struct MinimapWorldEnv {
        MinimapWorldEnv() {
            BOOST_REQUIRE(WorldResourceManager::Instance().init());
            BOOST_REQUIRE(WorldManager::Instance().init());
        }

        ~MinimapWorldEnv() {
            WorldManager::Instance().unloadWorld();
            WorldManager::Instance().clean();
            WorldResourceManager::Instance().clean();
        }
    } env;

    VoidLight::WorldGenerationConfig config;
    config.width = 64;
    config.height = 64;
    config.seed = 7;
    config.elevationFrequency = 0.1f;
    config.humidityFrequency = 0.1f;
    config.waterLevel = 0.3f;
    config.mountainLevel = 0.7f;
    config.populate = false;
    BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(config));

    UIManager::Instance().onWindowResize(1920, 1080);
    auto player = createPlayer(Vector2D(0.0f, 0.0f));
    HudController controller(player);
    controller.setVisible(false);
    controller.initializeMinimap();
    controller.update(0.0f);

    std::string worldId;
    int chunksX = 0;
    int chunksY = 0;
    std::vector<uint8_t> bytes;
    BOOST_REQUIRE(WorldManager::Instance().copyDiscovery(worldId, chunksX, chunksY, bytes));
    bool bitsClear = true;
    for (uint8_t byte : bytes) {
        if (byte != 0) {
            bitsClear = false;
            break;
        }
    }
    BOOST_CHECK(bitsClear);

    BOOST_REQUIRE(WorldManager::Instance().markPlayerDiscovery(0, 0));
    controller.update(0.0f);
    BOOST_REQUIRE(WorldManager::Instance().copyDiscovery(worldId, chunksX, chunksY, bytes));
    bool bitsMarked = false;
    for (uint8_t byte : bytes) {
        if (byte != 0) {
            bitsMarked = true;
            break;
        }
    }
    BOOST_CHECK(bitsMarked);

    controller.setVisible(true);
    auto& ui = UIManager::Instance();
    int explored = 0;
    for (int index = 0; index < HudController::MINIMAP_CELL_COUNT; ++index) {
        const std::string cellId(HudController::minimapCellId(index));
        if (!ui.isComponentVisible(cellId)) {
            continue;
        }
        const SDL_Color color = ui.getComponentStyle(cellId).backgroundColor;
        if (sameColor(color, 78, 120, 72, 255)) {
            ++explored;
        }
    }
    BOOST_CHECK(explored > 0);
}

BOOST_AUTO_TEST_CASE(TestMinimapTrackedVillagerMarkFollows) {
    struct MinimapWorldEnv {
        MinimapWorldEnv() {
            BOOST_REQUIRE(WorldResourceManager::Instance().init());
            BOOST_REQUIRE(WorldManager::Instance().init());
        }

        ~MinimapWorldEnv() {
            WorldManager::Instance().unloadWorld();
            WorldManager::Instance().clean();
            WorldResourceManager::Instance().clean();
        }
    } env;

    VoidLight::WorldGenerationConfig config;
    config.width = 64;
    config.height = 64;
    config.seed = 7;
    config.elevationFrequency = 0.1f;
    config.humidityFrequency = 0.1f;
    config.waterLevel = 0.3f;
    config.mountainLevel = 0.7f;
    config.populate = false;
    BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(config));

    UIManager::Instance().onWindowResize(1920, 1080);
    auto player = createPlayer(tilePosition(32, 32));
    BOOST_REQUIRE(WorldManager::Instance().markPlayerDiscovery(32, 32));
    const EntityHandle villager = VoidLight::spawnNpc(tilePosition(33, 32), "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());

    HudController controller(player);
    controller.initializeMinimap();
    controller.update(0.0f);

    BOOST_CHECK_EQUAL(countVisibleMinimapMarks(), 1);
    const std::string markId = firstVisibleMinimapMarkId();
    BOOST_REQUIRE(!markId.empty());

    auto& ui = UIManager::Instance();
    const UIRect mark = ui.getBounds(markId);
    BOOST_CHECK_EQUAL(mark.width, 4);
    BOOST_CHECK_EQUAL(mark.height, 4);
    const UIStyle markStyle = ui.getComponentStyle(markId);
    BOOST_CHECK(sameColor(markStyle.backgroundColor, 64, 196, 220, 255));
    BOOST_CHECK_EQUAL(markStyle.borderWidth, 0);

    const UIRect playerMarker = ui.getBounds(std::string(HudController::MINIMAP_PLAYER_ID));
    BOOST_CHECK_EQUAL(mark.x, playerMarker.x + 2);
    BOOST_CHECK_EQUAL(mark.y, playerMarker.y);

    auto& edm = EntityDataManager::Instance();
    const size_t villagerIndex = edm.getIndex(villager);
    BOOST_REQUIRE_NE(villagerIndex, SIZE_MAX);
    edm.getTransformByIndex(villagerIndex).position = tilePosition(34, 32);
    controller.update(0.0f);

    BOOST_CHECK_EQUAL(countVisibleMinimapMarks(), 1);
    const UIRect moved = ui.getBounds(markId);
    BOOST_CHECK_EQUAL(moved.x, mark.x + 2);
    BOOST_CHECK_EQUAL(moved.y, mark.y);

    controller.setVisible(false);
    BOOST_CHECK(!ui.isComponentVisible(std::string(HudController::MINIMAP_PANEL_ID)));
    BOOST_CHECK(!ui.isComponentVisible(markId));
}

BOOST_AUTO_TEST_CASE(TestMinimapAnonymousDeerDoesNotMark) {
    struct MinimapWorldEnv {
        MinimapWorldEnv() {
            BOOST_REQUIRE(WorldResourceManager::Instance().init());
            BOOST_REQUIRE(WorldManager::Instance().init());
        }

        ~MinimapWorldEnv() {
            WorldManager::Instance().unloadWorld();
            WorldManager::Instance().clean();
            WorldResourceManager::Instance().clean();
        }
    } env;

    VoidLight::WorldGenerationConfig config;
    config.width = 64;
    config.height = 64;
    config.seed = 7;
    config.elevationFrequency = 0.1f;
    config.humidityFrequency = 0.1f;
    config.waterLevel = 0.3f;
    config.mountainLevel = 0.7f;
    config.populate = false;
    BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(config));

    UIManager::Instance().onWindowResize(1920, 1080);
    auto player = createPlayer(tilePosition(32, 32));
    BOOST_REQUIRE(WorldManager::Instance().markPlayerDiscovery(32, 32));
    const EntityHandle deer =
        EntityDataManager::Instance().createAnimal(tilePosition(33, 32), "Deer", "Adult");
    BOOST_REQUIRE(deer.isValid());

    HudController controller(player);
    controller.initializeMinimap();
    controller.update(0.0f);
    BOOST_CHECK_EQUAL(countVisibleMinimapMarks(), 0);

    const EntityHandle villager = VoidLight::spawnNpc(tilePosition(34, 32), "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());
    controller.update(0.0f);
    BOOST_CHECK_EQUAL(countVisibleMinimapMarks(), 1);
}

BOOST_AUTO_TEST_CASE(TestMinimapTrackedMarkHidesWhenUnexploredOrOutsideWindow) {
    struct MinimapWorldEnv {
        MinimapWorldEnv() {
            BOOST_REQUIRE(WorldResourceManager::Instance().init());
            BOOST_REQUIRE(WorldManager::Instance().init());
        }

        ~MinimapWorldEnv() {
            WorldManager::Instance().unloadWorld();
            WorldManager::Instance().clean();
            WorldResourceManager::Instance().clean();
        }
    } env;

    VoidLight::WorldGenerationConfig config;
    config.width = 128;
    config.height = 128;
    config.seed = 7;
    config.elevationFrequency = 0.1f;
    config.humidityFrequency = 0.1f;
    config.waterLevel = 0.3f;
    config.mountainLevel = 0.7f;
    config.populate = false;
    BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(config));

    UIManager::Instance().onWindowResize(1920, 1080);
    auto player = createPlayer(tilePosition(32, 32));
    BOOST_REQUIRE(WorldManager::Instance().markPlayerDiscovery(32, 32));
    const EntityHandle villager = VoidLight::spawnNpc(tilePosition(1, 1), "Human", "Villager");
    BOOST_REQUIRE(villager.isValid());

    HudController controller(player);
    controller.initializeMinimap();
    controller.update(0.0f);
    BOOST_CHECK_EQUAL(countVisibleMinimapMarks(), 0);

    auto& edm = EntityDataManager::Instance();
    const size_t villagerIndex = edm.getIndex(villager);
    BOOST_REQUIRE_NE(villagerIndex, SIZE_MAX);
    BOOST_REQUIRE(WorldManager::Instance().markPlayerDiscovery(72, 32));
    player->setPosition(tilePosition(33, 32));
    edm.getTransformByIndex(villagerIndex).position = tilePosition(72, 32);
    controller.update(0.0f);

    auto& ui = UIManager::Instance();
    const int neighborChunkCol = 8;
    const int neighborChunkRow = 4;
    const std::string neighborCellId(
        HudController::minimapCellId(neighborChunkRow * 9 + neighborChunkCol));
    BOOST_REQUIRE(ui.isComponentVisible(neighborCellId));
    BOOST_CHECK(sameColor(ui.getComponentStyle(neighborCellId).backgroundColor, 78, 120, 72, 255));
    BOOST_CHECK_EQUAL(countVisibleMinimapMarks(), 0);

    edm.getTransformByIndex(villagerIndex).position = tilePosition(34, 32);
    controller.update(0.0f);
    BOOST_CHECK_EQUAL(countVisibleMinimapMarks(), 1);
}

BOOST_AUTO_TEST_CASE(TestMinimapTrackedMarkOverflowKeepsClosest) {
    struct MinimapWorldEnv {
        MinimapWorldEnv() {
            BOOST_REQUIRE(WorldResourceManager::Instance().init());
            BOOST_REQUIRE(WorldManager::Instance().init());
        }

        ~MinimapWorldEnv() {
            WorldManager::Instance().unloadWorld();
            WorldManager::Instance().clean();
            WorldResourceManager::Instance().clean();
        }
    } env;

    VoidLight::WorldGenerationConfig config;
    config.width = 64;
    config.height = 64;
    config.seed = 7;
    config.elevationFrequency = 0.1f;
    config.humidityFrequency = 0.1f;
    config.waterLevel = 0.3f;
    config.mountainLevel = 0.7f;
    config.populate = false;
    BOOST_REQUIRE(WorldManager::Instance().loadNewWorld(config));

    UIManager::Instance().onWindowResize(1920, 1080);
    auto player = createPlayer(tilePosition(32, 32));
    BOOST_REQUIRE(WorldManager::Instance().markPlayerDiscovery(32, 32));

    std::vector<EntityHandle> villagers;
    villagers.reserve(257);
    for (int index = 0; index < 256; ++index) {
        const EntityHandle villager =
            VoidLight::spawnNpc(tilePosition(32, 32), "Human", "Villager");
        BOOST_REQUIRE(villager.isValid());
        villagers.push_back(villager);
    }
    const EntityHandle farVillager =
        VoidLight::spawnNpc(tilePosition(36, 32), "Human", "Villager");
    BOOST_REQUIRE(farVillager.isValid());

    HudController controller(player);
    controller.initializeMinimap();
    controller.update(0.0f);
    BOOST_CHECK_EQUAL(countVisibleMinimapMarks(), 256);

    auto& edm = EntityDataManager::Instance();
    const size_t farIndex = edm.getIndex(farVillager);
    const size_t nearIndex = edm.getIndex(villagers.front());
    BOOST_REQUIRE_NE(farIndex, SIZE_MAX);
    BOOST_REQUIRE_NE(nearIndex, SIZE_MAX);
    edm.getTransformByIndex(farIndex).position = tilePosition(32, 32);
    edm.getTransformByIndex(nearIndex).position = tilePosition(36, 32);
    controller.update(0.0f);
    BOOST_CHECK_EQUAL(countVisibleMinimapMarks(), 256);

    auto& ui = UIManager::Instance();
    const UIRect playerTileMark = ui.getBounds(std::string(HudController::MINIMAP_PLAYER_ID));
    UIRect farTileMark = playerTileMark;
    farTileMark.x += 8;
    int onPlayerTile = 0;
    int onFarTile = 0;
    for (int index = 0; index < HudController::MINIMAP_MARK_COUNT; ++index) {
        const std::string markId(HudController::minimapMarkId(index));
        if (!ui.isComponentVisible(markId)) {
            continue;
        }
        const UIRect mark = ui.getBounds(markId);
        if (sameRect(mark, playerTileMark)) {
            ++onPlayerTile;
        }
        if (sameRect(mark, farTileMark)) {
            ++onFarTile;
        }
    }
    BOOST_CHECK_EQUAL(onPlayerTile, 256);
    BOOST_CHECK_EQUAL(onFarTile, 0);
}

BOOST_AUTO_TEST_SUITE_END()
