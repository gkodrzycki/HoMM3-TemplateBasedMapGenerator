#include "./GuardPlacer.hpp"

#include "../../global/GridSearch.hpp"

GuardPlacer::GuardPlacer(Map &map) : map(map) {}

void GuardPlacer::placeBorderGuards() {
    RoadVector roadVector = map.getRoadVector();
    ZoneMap zoneMap       = map.getZoneMap();

    std::map<pair<int, int>, int> guardStrengths; // (zoneA, zoneB) -> guard strength

    auto connections = map.getTemplateInfo().getConnections();
    for (const auto &connection : connections) {
        int zoneA                      = connection.getZone1();
        int zoneB                      = connection.getZone2();
        guardStrengths[{zoneA, zoneB}] = connection.getValue();
        guardStrengths[{zoneB, zoneA}] = connection.getValue();
    }

    std::map<pair<int, int>, int> roadsBetween;
    vector<int3> guards;
    auto isGuarded = [&](const int3 &p) {
        return any_of(guards.begin(), guards.end(), [&](const int3 &guard) {
            return abs(p.x - guard.x) <= 1 && abs(p.y - guard.y) <= 1;
        });
    };
    for (const auto &road : roadVector) {
        vector<int3> path = road->getPath();
        if (path.empty())
            continue;

        // Determine the two zones connected by this road
        int zoneA = -1, zoneB = -1;
        for (const auto &pos : path) {
            auto tile = map.getTile(pos);
            if (!tile)
                continue;
            int zid = tile->getZoneID();
            if (zoneA == -1)
                zoneA = zid;
            else if (zid != zoneA && zoneB == -1)
                zoneB = zid;
        }

        if (zoneA == -1 || zoneB == -1)
            continue;

        int3 centerA = zoneMap[zoneA]->getCenter();
        int3 centerB = zoneMap[zoneB]->getCenter();

        auto neighbors8 = [](const int3 &p) {
            array<int3, 8> out;
            for (int i = 0; i < 8; i++)
                out[i] = p + directions8[i];
            return out;
        };

        vector<int3> tilesOnBorder;
        for (const auto &pos : path) {
            for (auto neighbour : neighbors8(pos)) {
                if (map.getTile(neighbour)->getZoneID() != map.getTile(pos)->getZoneID()) {
                    tilesOnBorder.push_back(pos);
                }
            }
        }
        auto passable = [&](const int3 &p) -> bool {
            auto tile = map.getTile(p);
            if (!tile)
                return false;
            if (tile->isTileType("BbOT"))
                return false;
            if (tile->getZoneID() != zoneA && tile->getZoneID() != zoneB)
                return false;
            return true;
        };
        vector<int3> candidates =
            bfs_collect_depth_xy(map.getSearchCtx(), tilesOnBorder, 2, neighbors8, passable);
        set<int3> pathSet(path.begin(), path.end());

        stable_partition(candidates.begin(), candidates.end(),
                         [&](const int3 &p) { return pathSet.count(p) > 0; });

        // Two connections of the same zones can share a road, and its guard
        auto open = [&](const int3 &p) { return passable(p) && !isGuarded(p); };
        if (bfs_path_xy(map.getSearchCtx(), centerA, centerB, neighbors8, open).empty())
            continue;

        int mostBorderTiles = -1;
        int3 bestGuardPos;

        for (const auto &candidatePos : candidates) {
            // Taken by a pickup or by the guard of a treasure
            if (map.getTile(candidatePos)->isTileType("oG"))
                continue;
            // Skip candidates whose 3x3 block would overlap zone centers
            if (abs(candidatePos.x - centerA.x) <= 1 && abs(candidatePos.y - centerA.y) <= 1)
                continue;
            if (abs(candidatePos.x - centerB.x) <= 1 && abs(candidatePos.y - centerB.y) <= 1)
                continue;

            auto passable = [&](const int3 &p) -> bool {
                auto tile = map.getTile(p);
                if (!tile)
                    return false;
                if (tile->isTileType("BbOT"))
                    return false;
                // 3x3 blocked area around the guard candidate
                if (abs(p.x - candidatePos.x) <= 1 && abs(p.y - candidatePos.y) <= 1)
                    return false;
                if (tile->getZoneID() != zoneA && tile->getZoneID() != zoneB)
                    return false;
                return !isGuarded(p);
            };

            auto reachPath =
                bfs_path_xy(map.getSearchCtx(), centerA, centerB, neighbors8, passable);
            if (reachPath.empty()) {
                int borderTileCount = 0;
                for (auto dir : directions8) {
                    int3 neighborPos = candidatePos + dir;
                    auto tilePtr     = map.getTile(neighborPos);
                    if (tilePtr != nullptr && tilePtr->isTileType("B")) {
                        borderTileCount++;
                    }
                }
                if (borderTileCount > mostBorderTiles) {
                    mostBorderTiles = borderTileCount;
                    bestGuardPos    = candidatePos;
                }
            }
        }

        if (mostBorderTiles == -1) {
            // There is another way between the zones, so no place closes them alone. The guard
            // stands on this road, the next road gets its own.
            for (const auto &pos : tilesOnBorder) {
                if (!map.getTile(pos)->isTileType("oG") && !isGuarded(pos)) {
                    mostBorderTiles = 0;
                    bestGuardPos    = pos;
                    break;
                }
            }
        }

        if (mostBorderTiles != -1) {
            int road = roadsBetween[{zoneA, zoneB}]++;
            GuardHandler guardHandler(map,
                                      map.getRNG().fork("border guard", {zoneA, zoneB, road}));
            int guardValue = guardStrengths[{zoneA, zoneB}];
            auto guardPtr =
                guardHandler.createGuard(GuardTypeHandler::BORDER, bestGuardPos, guardValue);
            if (guardPtr != nullptr) {
                map.addCreature(guardPtr);
                guards.push_back(bestGuardPos);
            }
        } else {
            map.warn("no place for a guard between zones " + to_string(zoneA) + " and " +
                     to_string(zoneB));
        }
    }
}

void GuardPlacer::placeMineGuards() {
    ObjectVector objectVector = map.getObjectVector();
    int3 down                 = int3(-1, 1, 0);

    std::map<pair<int, MineType>, int> minesOfType;
    for (const auto &object : objectVector) {
        if (auto mine = dynamic_pointer_cast<Mine>(object)) {
            // Named by the mine, not by its place, so the guard stays the same when the mine moves
            int zoneID    = map.getTile(mine->getPosition())->getZoneID();
            MineType type = mine->getMineType();
            int number    = minesOfType[{zoneID, type}]++;

            GuardHandler guardHandler(
                map, map.getRNG().fork("mine guard", {zoneID, static_cast<int>(type), number}));
            auto guardPtr =
                guardHandler.createGuard(GuardTypeHandler::MINE, mine->getPosition() + down);

            if (guardPtr != nullptr) {
                map.addCreature(guardPtr);
            }
        }
    }
}

void GuardPlacer::placeMonolithGuards() {
    MonolithVector monolithVector = map.getMonolithVector();

    for (size_t i = 0; i < monolithVector.size(); i++) {
        const auto &monoliths = monolithVector[i];
        int guardValue        = map.getMonolithGuardValues()[i];
        int3 monolithFromPos = monoliths.first->getPosition();
        int3 monolithDestPos = monoliths.second->getPosition();

        int3 belowFromPos = monolithFromPos + int3(0, 1, 0);
        int3 belowDestPos = monolithDestPos + int3(0, 1, 0);

        GuardHandler guardHandlerFrom(
            map, map.getRNG().fork("monolith guard", {monolithFromPos.x, monolithFromPos.y}));
        auto guardPtrFrom = 
            guardHandlerFrom.createGuard(GuardTypeHandler::BORDER, belowFromPos, guardValue);
        if (guardPtrFrom != nullptr) {
            map.addCreature(guardPtrFrom);
        }

        GuardHandler guardHandlerDest(
            map, map.getRNG().fork("monolith guard", {monolithDestPos.x, monolithDestPos.y}));
        auto guardPtrDest = 
            guardHandlerDest.createGuard(GuardTypeHandler::BORDER, belowDestPos, guardValue);
        if (guardPtrDest != nullptr) {
            map.addCreature(guardPtrDest);
        }
    }
}

void GuardPlacer::placeTreasureGuards() {

    auto guardValueMap = map.getGuardValueMap();
    for (int x = 0; x < map.getWidth(); x++) {
        for (int y = 0; y < map.getHeight(); y++) {
            int3 tilePos = int3(x, y, 0);
            auto tile    = map.getTile(tilePos);
            if (!tile || !tile->isTileType("G"))
                continue;

            if (map.getTemplateInfo().getDebug() > 1) {
                cerr << "Placing treasure guard at position " << tilePos.toString()
                     << " with value " << guardValueMap[tilePos] << endl;
            }

            GuardHandler guardHandler(map, map.getRNG().fork("treasure guard", {x, y}));
            auto guardPtr = guardHandler.createGuard(GuardTypeHandler::TREASURE, tilePos,
                                                     guardValueMap[tilePos]);
            if (guardPtr != nullptr) {
                map.addCreature(guardPtr);
            }
        }
    }
}
void GuardPlacer::placeGuards() {
    placeBorderGuards();
    placeMineGuards();
    placeMonolithGuards();
    placeTreasureGuards();
}
