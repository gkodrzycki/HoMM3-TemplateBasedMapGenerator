#include "./ObjectPlacer.hpp"

ObjectPlacer::ObjectPlacer(Map &map) : map(map) {
    treasureInfo.loadFromJson("./stats/treasureInfo.json");
}

void ObjectPlacer::placeTreasure(string treasureName, int3 pos) {
    Treasure treasure(1, pos, treasureName);
    auto treasurePtr = make_shared<Treasure>(treasure);
    for (const auto &def : treasureInfo.allObjects) {
        if (def.objectName == treasureName)
            treasurePtr->setEntryPoint(def.entryPoint);
    }
    map.addTreasure(treasurePtr);
}

void ObjectPlacer::placeArtifact(ArtifactType artifactType, int3 pos) {
    Artifact artifact(artifactType, pos, "Artifact");
    auto artifactPtr = make_shared<Artifact>(artifact);
    map.addTreasure(artifactPtr);
}

void ObjectPlacer::placeResource(ResourceType resourceType, int3 pos, int quantity) {
    Resource resource(resourceType, quantity, pos, "Resource");
    auto resourcePtr = make_shared<Resource>(resource);
    map.addTreasure(resourcePtr);
}

void ObjectPlacer::placeMine(int3 pos, MineType mineType) {
    Mine mine(mineType, -1, pos, "Mine");
    auto minePtr = make_shared<Mine>(mine);

    map.addObject(minePtr);
    map.fixNeighbourTiles(pos, getMineSize(mineType), getMineRealSize(mineType),
                          map.getTile(pos)->getZoneID());
}

void ObjectPlacer::placeMines() {
    int mapWidth  = map.getWidth();
    int mapHeight = map.getHeight();

    int3 mineSize   = int3(4, 2, 0); // the largest mine
    int3 mineOffset = int3(1, 1, 0); // the row below and the column to the right stay free
    int3 mineFront  = int3(-1, 1, 0);

    std::map<int, vector<int3>> zoneTiles;

    for (int x = 0; x < mapWidth; x++) {
        for (int y = 0; y < mapHeight; y++) {
            int3 tilePos = int3(x, y, 0);
            if (map.getTile(tilePos)->isTileType("FO") &&
                isInside(2, 2, mapWidth - 2, mapHeight - 2, tilePos) &&
                !map.checkPlacementConflict(tilePos, mineSize, "BbTRr", mineOffset)) {
                zoneTiles[map.getTile(tilePos)->getZoneID()].push_back(tilePos);
            }
        }
    }

    auto zoneMap = map.getZoneMap();
    for (const auto &[zoneID, zone] : zoneMap) {
        GroupSettingMap &groupSettingMap = map.getGroupSettingMap();
        string zoneType                  = zone->getType();
        string zoneHash                  = map.getZoneHash(zoneID);

        auto minimumMinesCount =
            map.getTemplateInfo().getZoneById(zoneID).getMinimumMines().mineCounts;

        vector<int3> placedObjects;
        auto objectVector = map.getObjectVector();
        for (const auto &object : objectVector) {
            if (auto town = dynamic_pointer_cast<Town>(object)) {
                if (map.getTile(town->getPosition())->getZoneID() == zoneID) {
                    placedObjects.push_back(town->getPosition());
                }
            }
        }

        vector<int3> minePositions;
        vector<MineType> mineTypeOrder;
        for (const auto &[mineType, count] : minimumMinesCount) {
            for (int i = 0; i < count; i++)
                mineTypeOrder.push_back(mineType);
        }
        int totalMinesToPlace = mineTypeOrder.size();

        // The order comes from the kind of zone, not from the mine counts: zones of a group get the
        // same order, and one more mine in a zone does not reorder the others.
        std::map<MineType, int> seen;
        map.getRNG()
            .fork("mine order " + zoneType)
            .shuffle(mineTypeOrder, [&](MineType mineType) {
                return getEnumName(mineType) + to_string(seen[mineType]++);
            });

        // want to keep sawmill and ore pit on first and second place
        auto next = mineTypeOrder.begin();
        for (MineType first : {MineType::MINE_SAWMILL, MineType::MINE_ORE_PIT}) {
            auto it = find(next, mineTypeOrder.end(), first);
            if (it != mineTypeOrder.end()) {
                rotate(next, it, it + 1);
                next++;
            }
        }

        if (groupSettingMap[zoneHash]->isOrderSet()) {
            mineTypeOrder = groupSettingMap[zoneHash]->getOrder();
        } else {
            groupSettingMap[zoneHash]->setOrder(mineTypeOrder);
        }

        // Places a player can get to. Obstacles on the way do not matter, fixReachability opens them.
        auto &ctx = map.getSearchCtx();
        map.measureDistances(zone->getCenter(), zoneID);
        auto &tiles = zoneTiles[zoneID];
        tiles.erase(remove_if(tiles.begin(), tiles.end(),
                              [&](const int3 &pos) {
                                  return reach_dist(ctx, pos + mineFront) ==
                                         numeric_limits<int>::max();
                              }),
                    tiles.end());

        for (int i = 0; i < totalMinesToPlace; i++) {
            // Free places first, then places on obstacles
            vector<int3> freeTiles;
            for (const auto &pos : tiles) {
                if (map.getTile(pos)->isTileType("F"))
                    freeTiles.push_back(pos);
            }
            float tolerance = (zoneType == "treasure") ? 0.6f : 0.8f;
            int3 minePos    = map.findBestDistributedPosition(
                freeTiles.empty() ? tiles : freeTiles, minePositions, placedObjects,
                zone->getCenter(), map.getRNG().fork("mine position", {zoneID}), tolerance, -1, 2);

            if (minePos.x == -1)
                break;

            minePositions.push_back(minePos);
            tiles.erase(remove_if(tiles.begin(), tiles.end(),
                                  [&](const int3 &pos) {
                                      return abs(pos.x - minePos.x) < mineSize.x + mineOffset.x &&
                                             abs(pos.y - minePos.y) < mineSize.y + mineOffset.y;
                                  }),
                        tiles.end());
        }

        // The first mine goes to the place nearest to the zone center, the next one to the place
        // nearest to the first, and so on.
        int3 current = zone->getCenter();
        size_t placed = 0;
        for (; placed < mineTypeOrder.size() && !minePositions.empty(); placed++) {
            map.measureDistances(current, zoneID);
            auto nearest = min_element(minePositions.begin(), minePositions.end(),
                                       [&](const int3 &a, const int3 &b) {
                                           return reach_dist(ctx, a + mineFront) <
                                                  reach_dist(ctx, b + mineFront);
                                       });
            if (reach_dist(ctx, *nearest + mineFront) == numeric_limits<int>::max())
                break;

            placeMine(*nearest, mineTypeOrder[placed]);
            current = *nearest + mineFront;
            minePositions.erase(nearest);
        }
        for (; placed < mineTypeOrder.size(); placed++) {
            map.warn("no room for " + getEnumName(mineTypeOrder[placed]) + " in zone " +
                     to_string(zoneID));
        }
    }
}

void ObjectPlacer::placeMineResources() {
    int3 left  = int3(-2, 1, 0);
    int3 right = int3(0, 1, 0);

    for (auto &object : map.getObjectVector()) {
        if (auto mine = dynamic_pointer_cast<Mine>(object)) {

            auto mineType             = mine->getMineType();
            ResourceType resourceType = mineTypeToResourceType(mineType);

            int3 pos = mine->getPosition();
            placeResource(resourceType, pos + left, 0);
            map.getTile(pos + left)->setTileType(TileType::TILE_OCCUPIED);
            placeResource(resourceType, pos + right, 0);
            map.getTile(pos + right)->setTileType(TileType::TILE_OCCUPIED);
        }
    }
}

void ObjectPlacer::placeAnchoredObjects() {
    for (auto &[zoneID, zone] : map.getZoneMap()) {
        const auto rules = map.getTemplateInfo().getZoneById(zoneID).getAnchoredObjects();
        if (rules.empty())
            continue;

        for (size_t ruleID = 0; ruleID < rules.size(); ruleID++) {
            const auto &rule = rules[ruleID];
            const RNG rng    = map.getRNG().fork("anchored object", {zoneID, (int)ruleID});

            // Default anchor: zone center. Optional explicit castle anchor.
            int3 anchorEntry = zone->getCenter();
            if (rule.anchor == "castle") {
                anchorEntry = int3(-1, -1, 0);
                for (const auto &obj : map.getObjectVector()) {
                    if (auto town = dynamic_pointer_cast<Town>(obj)) {
                        if (town->getOwner() > 0 &&
                            map.getTile(town->getPosition())->getZoneID() == zoneID) {
                            anchorEntry = town->getPosition() + town->getEntryPoint();
                            break;
                        }
                    }
                }
                if (anchorEntry.x == -1) {
                    cerr << "No player castle in zone " << zoneID << ", skipping anchored object '"
                         << rule.objectName << "'\n";
                    continue;
                }
            } else if (rule.anchor != "zone_center") {
                cerr << "Unsupported anchor '" << rule.anchor << "' for anchored object '"
                     << rule.objectName << "', using zone_center\n";
            }

            const MapObjectDefinition *objDef = nullptr;
            for (const auto &def : treasureInfo.allObjects) {
                if (def.objectName == rule.objectName) {
                    objDef = &def;
                    break;
                }
            }
            if (!objDef) {
                throw runtime_error("Anchored object '" + rule.objectName +
                                    "' not found in treasureInfo.json");
            }

            // Best is the wanted distance or up to 5 steps more, then up to 5 steps less, then the
            // same on obstacles, then any other distance.
            const int radius = 5;
            const int wanted = rule.distance;
            auto penalty     = [&](int distance, bool free) {
                int more = distance - wanted;
                if (abs(more) > radius)
                    return 1000 + abs(more);
                return (more >= 0 ? more : radius - more) + (free ? 0 : 100);
            };

            map.measureDistances(anchorEntry, zoneID);
            vector<pair<int, int3>> candidates; // penalty, position
            for (int x = 0; x < map.getWidth(); x++) {
                for (int y = 0; y < map.getHeight(); y++) {
                    int3 entryTile(x, y, 0);
                    int distance = reach_dist(map.getSearchCtx(), entryTile);
                    auto tile    = map.getTile(entryTile);
                    if (distance == numeric_limits<int>::max() || !tile->isTileType("FO"))
                        continue;
                    int3 objectPos = entryTile - objDef->entryPoint;
                    if (!map.checkPlacementConflict(objectPos, objDef->size, "BoTRrG",
                                                    int3(1, 1, 0)))
                        candidates.push_back(
                            {penalty(distance, tile->isTileType("F")), objectPos});
                }
            }
            sort(candidates.begin(), candidates.end());

            for (int c = 0; c < rule.count; c++) {
                if (candidates.empty()) {
                    map.warn("no room for " + rule.objectName + " in zone " + to_string(zoneID));
                    break;
                }
                vector<int3> best;
                for (const auto &[p, pos] : candidates) {
                    if (p == candidates[0].first)
                        best.push_back(pos);
                }

                int3 chosenPos = rng.pick(best);
                placeTreasure(rule.objectName, chosenPos);
                map.fixNeighbourTiles(chosenPos, objDef->size, objDef->realSize, zoneID,
                                      int3(0, 0, 0));
                // Remove candidates now conflicting with the placed object.
                candidates.erase(remove_if(candidates.begin(), candidates.end(),
                                           [&](const pair<int, int3> &p) {
                                               return map.checkPlacementConflict(
                                                   p.second, objDef->size, "BoTRrG",
                                                   int3(1, 1, 0));
                                           }),
                                 candidates.end());
            }
        }
    }
}

double ObjectPlacer::evalTreasureCandidate(int3 candidatePosition,
                                           vector<vector<int>> &tilesTreeCount,
                                           const vector<int3> &reachableTiles,
                                           int acceptableBlockedTiles) {
    double score = 0.0;

    for (int i = 0; i < 8; i++) {
        auto neighborPos = candidatePosition + directions8[i];
        if (!map.getTile(neighborPos))
            continue;
        if (map.getTile(neighborPos)->isTileType("OBb")) {
            score += 1.0;
        } else {
            score += tilesTreeCount[neighborPos.x][neighborPos.y];
        }
    }

    auto passableWithCandidate = [&](const int3 &p) -> bool {
        auto tile = map.getTile(p);
        if (!tile)
            return false;
        if (tile->isTileType("BbOT"))
            return false;
        if (abs(p.x - candidatePosition.x) <= 1 && abs(p.y - candidatePosition.y) <= 1)
            return false;
        if (tile->getZoneID() != map.getTile(candidatePosition)->getZoneID())
            return false;
        return true;
    };
    auto neighbours8 = [&](const int3 &p) {
        std::array<int3, 8> out;
        for (int i = 0; i < 8; i++)
            out[i] = p + directions8[i];
        return out;
    };

    auto zoneCenter = map.getZoneMap()[map.getTile(candidatePosition)->getZoneID()]->getCenter();
    vector<pair<int, int3>> source = {{2, zoneCenter}};

    if (abs(candidatePosition.x - zoneCenter.x) <= 1 &&
        abs(candidatePosition.y - zoneCenter.y) <= 1)
        return numeric_limits<double>::min();

    auto &ctx = map.getSearchCtx();
    bfs_claim_xy(ctx, source, neighbours8, passableWithCandidate);
    auto reached = [&](const int3 &p) {
        return isInside(0, 0, ctx.W, ctx.H, p) && !ctx.fresh(ctx.idx(p));
    };

    // Tiles that nobody gets to, or next to, without passing the guard
    int blockedTiles = 0;
    for (const auto &tilePos : reachableTiles) {
        if (reached(tilePos))
            continue;
        bool isBlocked = true;
        for (int i = 0; i < 8; i++) {
            if (reached(tilePos + directions8[i])) {
                isBlocked = false;
                break;
            }
        }
        if (isBlocked) {
            blockedTiles++;
        }
    }
    if (blockedTiles < acceptableBlockedTiles) {
        score += blockedTiles * 2;
    } else {
        score -= (blockedTiles - acceptableBlockedTiles) * 2;
    }

    return score;
}

void ObjectPlacer::placeTreasures() {
    for (auto &[zoneID, zone] : map.getZoneMap()) {
        auto treasureSettingsVector = map.getTemplateInfo().getZoneById(zoneID).getTreasure();
        int settingsNumber          = treasureSettingsVector.size();
        for (int tier = 0; tier < settingsNumber; tier++) {
            auto treasureTier = treasureSettingsVector[tier];
            placeTreasuresFromTier(zoneID, tier, treasureTier);
        }
    }
}

vector<int3> ObjectPlacer::getPossibleTreasurePositions(int3 candidatePosition) {
    auto passableWithCandidate = [&](const int3 &p) -> bool {
        auto tile = map.getTile(p);
        if (!tile)
            return false;
        if (tile->isTileType("BbOT"))
            return false;
        if (abs(p.x - candidatePosition.x) <= 1 && abs(p.y - candidatePosition.y) <= 1)
            return false;
        if (tile->getZoneID() != map.getTile(candidatePosition)->getZoneID())
            return false;
        return true;
    };
    auto passableWithoutCandidate = [&](const int3 &p) -> bool {
        auto tile = map.getTile(p);
        if (!tile)
            return false;
        if (tile->isTileType("BbOT"))
            return false;
        if (tile->getZoneID() != map.getTile(candidatePosition)->getZoneID())
            return false;
        return true;
    };

    auto neighbours8 = [&](const int3 &p) {
        std::array<int3, 8> out;
        for (int i = 0; i < 8; i++)
            out[i] = p + directions8[i];
        return out;
    };

    int zoneID                     = map.getTile(candidatePosition)->getZoneID();
    auto zoneCenter                = map.getZoneMap()[zoneID]->getCenter();
    vector<pair<int, int3>> source = {{2, zoneCenter}};

    auto &ctx = map.getSearchCtx();
    auto claimedTilesWithoutCandidate =
        bfs_claim_xy_copy(ctx, source, neighbours8, passableWithoutCandidate);
    auto claimedTilesWithCandidate =
        bfs_claim_xy_copy(ctx, source, neighbours8, passableWithCandidate);

    vector<int3> possiblePositions;
    for (int x = 0; x < map.getWidth(); x++) {
        for (int y = 0; y < map.getHeight(); y++) {
            int3 tilePos = int3(x, y, 0);
            if (tilePos == candidatePosition)
                continue;
            if (claimedTilesWithoutCandidate[x][y] == 2 && claimedTilesWithCandidate[x][y] == 0 &&
                map.getTile(tilePos)->isTileType("F") &&
                map.getTile(tilePos)->getZoneID() == zoneID) {
                bool isGood = true;
                for (int i = 0; i < 8; i++) {
                    auto neighborPos = tilePos + directions8[i];
                    if (!map.getTile(neighborPos))
                        continue;
                    if (claimedTilesWithCandidate[neighborPos.x][neighborPos.y] == 2) {
                        isGood = false;
                        break;
                    }
                }
                if (isGood) {
                    possiblePositions.push_back(tilePos);
                }
            }
        }
    }

    return possiblePositions;
}

int ObjectPlacer::placeTreasuresNearCandidate(int3 candidatePosition, int desiredValue,
                                              const RNG &rng) {
    int currentValue = 0;

    auto &buildingCountMap  = map.getBuildingCountMap();
    auto &zoneBuildingCount = buildingCountMap[map.getTile(candidatePosition)->getZoneID()];
    string zoneType      = map.getZoneMap()[map.getTile(candidatePosition)->getZoneID()]->getType();
    vector<int3> offsets = {{-1, -1, 0}, {0, -1, 0}, {1, -1, 0}};

    // try to place one building
    vector<MapObjectDefinition> possibleBuildings;
    for (auto &object : treasureInfo.allObjects) {
        if (object.objectName == "libraryOfEnlightenment" &&
            zoneBuildingCount.find(object.objectName) != zoneBuildingCount.end() &&
            zoneBuildingCount[object.objectName] >= 1) {
            continue;
        }
        if (object.objectName == "dragonUtopia" &&
            zoneBuildingCount.find(object.objectName) != zoneBuildingCount.end() &&
            zoneBuildingCount[object.objectName] >= 1 && zoneType != "treasure") {
            continue;
        }

        if (object.value <= desiredValue && (object.category == ObjectCategory::VISITABLE ||
                                             object.category == ObjectCategory::CREATURE_BANK)) {

            bool canPlace = false;
            for (int i = 0; i < 3; i++) {
                int3 objectPos = candidatePosition + offsets[i] - object.entryPoint;
                if (map.checkPlacementConflict(objectPos, object.size, "BoTRrG", int3(1, 1, 0))) {
                    continue;
                }
                canPlace = true;
            }
            if (canPlace) {
                possibleBuildings.push_back(object);
            }
        }
    }

    if (possibleBuildings.size() != 0) {
        vector<string> buildingNames;
        vector<double> buildingWeights;
        for (const auto &building : possibleBuildings) {
            double weight   = building.value;
            int timesPlaced = zoneBuildingCount.find(building.objectName) != zoneBuildingCount.end()
                                  ? zoneBuildingCount.at(building.objectName)
                                  : 0;
            weight /= (1.0 + (timesPlaced * timesPlaced));
            buildingNames.push_back(building.objectName);
            buildingWeights.push_back(weight);
        }

        auto pickedIndex = rng.fork("building").pickWeighted(buildingNames, buildingWeights);
        auto pickedBuilding = possibleBuildings[pickedIndex];

        vector<int3> possibleObjectPos;
        for (int i = 0; i < 3; i++) {
            int3 objectPos = candidatePosition + offsets[i] - pickedBuilding.entryPoint;
            if (map.checkPlacementConflict(objectPos, pickedBuilding.size, "BoTRrG",
                                           int3(1, 1, 0))) {
                continue;
            }
            possibleObjectPos.push_back(objectPos);
        }
        int3 randomObjectPos = rng.fork("building position").pick(possibleObjectPos);

        placeTreasure(pickedBuilding.objectName, randomObjectPos);
        zoneBuildingCount[pickedBuilding.objectName]++;

        int zoneID = map.getTile(randomObjectPos)->getZoneID();
        map.fixNeighbourTiles(randomObjectPos, pickedBuilding.size, pickedBuilding.realSize, zoneID,
                              int3(0, 0, 0));
        currentValue += pickedBuilding.value;
    }

    vector<int3> possibleTreasurePositions = getPossibleTreasurePositions(candidatePosition);

    int numberOfTreasurePositions = possibleTreasurePositions.size();
    if (numberOfTreasurePositions == 0)
        return currentValue;

    rng.fork("pocket").shuffle(possibleTreasurePositions);
    for (const int3 &randomPos : possibleTreasurePositions) {
        if (currentValue >= desiredValue)
            break;

        int differenceValue                 = desiredValue - currentValue;
        MapObjectDefinition treasureToPlace = treasureInfo.allObjects[0];
        for (auto &object : treasureInfo.allObjects) {
            if (object.value <= differenceValue && (object.category == ObjectCategory::PICKUP ||
                                                    object.category == ObjectCategory::RESOURCE)) {
                treasureToPlace = object;
            }
        }

        int quantity = 1;
        if (treasureToPlace.category == ObjectCategory::RESOURCE) {
            int quantityToPlace =
                min(10, (differenceValue + treasureToPlace.value - 1) / treasureToPlace.value);
            placeCorrespondingResource(treasureToPlace.objectName, randomPos, quantityToPlace);
            quantity = quantityToPlace;
        } else {
            placeTreasure(treasureToPlace.objectName, randomPos);
        }

        map.getTile(randomPos)->setTileType(TileType::TILE_OCCUPIED);

        currentValue += treasureToPlace.value * quantity;
    }
    return currentValue;
}

void ObjectPlacer::placeCorrespondingResource(string objectName, int3 position, int quantity) {
    ResourceType type = ResourceType::RESOURCE_UNKNOWN;

    if (objectName == "Wood") {
        type = ResourceType::RESOURCE_WOOD;
    } else if (objectName == "Sulfur") {
        type = ResourceType::RESOURCE_SULFUR;
    } else if (objectName == "Crystal") {
        type = ResourceType::RESOURCE_CRYSTAL;
    } else if (objectName == "Gems") {
        type = ResourceType::RESOURCE_GEMS;
    } else if (objectName == "Ore") {
        type = ResourceType::RESOURCE_ORE;
    } else if (objectName == "Mercury") {
        type = ResourceType::RESOURCE_MERCURY;
    } else if (objectName == "Gold") {
        type = ResourceType::RESOURCE_GOLD;
    }

    placeResource(type, position, quantity);
}

void ObjectPlacer::placeTreasuresFromTier(int zoneID, int tier, TreasureTier treasureTier) {
    bool guarded           = tier <= 1 || treasureTier.low >= 2500;
    int mapWidth           = map.getWidth();
    int mapHeight          = map.getHeight();
    string monsterStrength = map.getTemplateInfo().getZoneById(zoneID).getMonsters().strength;

    vector<int3> placedObjects;
    vector<int3> placedTreasures;
    vector<int3> possiblePositions;
    int totalZoneArea = 0;

    for (int x = 0; x < mapWidth; x++) {
        for (int y = 0; y < mapHeight; y++) {
            int3 tilePos = int3(x, y, 0);
            if (map.getTile(tilePos)->getZoneID() == zoneID) {
                if (map.getTile(tilePos)->isTileType("F")) {
                    possiblePositions.push_back(tilePos);
                }
                totalZoneArea++;
            }
        }
    }

    // The border can cut a corner off the zone, nobody would get to a treasure there
    map.measureDistances(map.getZoneMap()[zoneID]->getCenter(), zoneID);
    possiblePositions.erase(remove_if(possiblePositions.begin(), possiblePositions.end(),
                                      [&](const int3 &pos) {
                                          return reach_dist(map.getSearchCtx(), pos) ==
                                                 numeric_limits<int>::max();
                                      }),
                            possiblePositions.end());

    auto objectVector = map.getObjectVector();
    for (const auto &object : objectVector) {
        if (auto mine = dynamic_pointer_cast<Mine>(object)) {
            if (map.getTile(mine->getPosition())->getZoneID() == zoneID) {
                placedObjects.push_back(mine->getPosition());
            }
        } else if (auto town = dynamic_pointer_cast<Town>(object)) {
            if (map.getTile(town->getPosition())->getZoneID() == zoneID) {
                placedObjects.push_back(town->getPosition());
            }
        }
    }
    auto treasureVector = map.getTreasureVector();
    for (const auto &treasure : treasureVector) {
        if (auto resource = dynamic_pointer_cast<Resource>(treasure)) {
            if (map.getTile(resource->getPosition())->getZoneID() == zoneID) {
                placedObjects.push_back(resource->getPosition());
            }
        } else if (auto artifact = dynamic_pointer_cast<Artifact>(treasure)) {
            if (map.getTile(artifact->getPosition())->getZoneID() == zoneID) {
                placedObjects.push_back(artifact->getPosition());
            }
        } else if (auto treasureObj = dynamic_pointer_cast<Treasure>(treasure)) {
            if (map.getTile(treasureObj->getPosition())->getZoneID() == zoneID) {
                placedObjects.push_back(treasureObj->getPosition());
            }
        }
    }

    int density = treasureTier.density;
    int low     = treasureTier.low;
    int high    = treasureTier.high;
    if (density <= 0)
        return;

    float minDistanceFactor = 10.0f;
    switch (map.getWidth()) {
    case 144:
        minDistanceFactor = 10.0f;
        break;
    case 108:
        minDistanceFactor = 5.0f;
        break;
    case 72:
        minDistanceFactor = 3.0f;
        break;
    default:
        minDistanceFactor = 2.0f;
    }
    // At least one tile apart, so that every round of the loop below uses up a position
    float minDistanceRelative = max(1.0f, sqrtf(totalZoneArea / density / minDistanceFactor));
    float minDistanceTotal    = 3;

    vector<int3> treasureCandidatesPruned;
    vector<int3> treasureCandidates;

    vector<MapObjectDefinition> resourcePiles;
    for (const auto &object : treasureInfo.allObjects) {
        if (object.category == ObjectCategory::RESOURCE)
            resourcePiles.push_back(object);
    }

    if (guarded) {
        treasureCandidatesPruned = generateTreasureCandidates(possiblePositions, 1);
        treasureCandidates       = generateTreasureCandidates(possiblePositions, 0);

        for (const auto placedObject : placedObjects) {
            filterCandidates(treasureCandidatesPruned, placedObject, minDistanceTotal);
            filterCandidates(treasureCandidates, placedObject, minDistanceTotal);
        }

        // Guard positions cannot be adjacent to road tiles
        auto isAdjacentToRoad = [&](const int3 &pos) {
            for (const auto &dir : directions8) {
                auto n = map.getTile(pos + dir);
                if (n && n->isTileType("r"))
                    return true;
            }
            return false;
        };

        auto eraseRoadAdjacent = [&](vector<int3> &v) {
            v.erase(remove_if(v.begin(), v.end(), isAdjacentToRoad), v.end());
        };

        eraseRoadAdjacent(treasureCandidatesPruned);
        eraseRoadAdjacent(treasureCandidates);

        evaluateCandidates(treasureCandidatesPruned, possiblePositions, zoneID,
                           map.getRNG().fork("guard position", {zoneID, tier}));
    }

    while (true) {

        int3 candidatePosition = int3(-1, -1, -1);

        if (guarded) {
            if (treasureCandidatesPruned.empty()) {
                candidatePosition =
                    treasureCandidates.empty() ? int3(-1, -1, -1) : treasureCandidates[0];
            } else {
                candidatePosition = treasureCandidatesPruned[0];
            }
        } else {
            candidatePosition = map.findBestDistributedPosition(
                possiblePositions, placedTreasures, placedObjects,
                map.getZoneMap()[zoneID]->getCenter(),
                map.getRNG().fork("pickup position", {zoneID, tier}), 0.8f, minDistanceRelative,
                minDistanceTotal);
        }

        if (candidatePosition.x == -1)
            break;

        if (guarded) {
            filterCandidates(treasureCandidatesPruned, candidatePosition, minDistanceRelative);
            filterCandidates(treasureCandidates, candidatePosition, minDistanceRelative);
            // An earlier treasure can have taken the place
            if (!map.getTile(candidatePosition)->isTileType("F"))
                continue;
        }

        RNG rng = map.getRNG().fork("treasure",
                                    {zoneID, tier, candidatePosition.x, candidatePosition.y});
        int valueToPlace = rng.nextInt(low, high);

        if (!guarded) {
            vector<MapObjectDefinition> possibleTreasures;
            for (auto &object : treasureInfo.allObjects) {
                if (object.value <= valueToPlace && object.value < 2500 &&
                    object.category == ObjectCategory::PICKUP) {
                    possibleTreasures.push_back(object);
                }
            }

            if (!possibleTreasures.empty()) {
                auto randomTreasure = rng.pick(
                    possibleTreasures, [](const MapObjectDefinition &o) { return o.objectName; });
                placeTreasure(randomTreasure.objectName, candidatePosition);
                map.getTile(candidatePosition)->setTileType(TileType::TILE_OCCUPIED);
            } else if (!resourcePiles.empty()) {
                // Nothing is that cheap: place a pile of resources instead
                auto pile =
                    rng.pick(resourcePiles, [](const MapObjectDefinition &o) { return o.objectName; });
                placeCorrespondingResource(pile.objectName, candidatePosition,
                                           max(1, min(10, valueToPlace / pile.value)));
                map.getTile(candidatePosition)->setTileType(TileType::TILE_OCCUPIED);
            }

        } else if (monsterStrength == "none") {
            placeTreasuresNearCandidate(candidatePosition, valueToPlace, rng);
        } else {
            int placedValue = placeTreasuresNearCandidate(candidatePosition, valueToPlace, rng);
            if (placedValue == 0) {
                continue;
            }
            map.getTile(candidatePosition)->setTileType(TileType::TILE_GUARD);
            int finalValue = placedValue * getModifierForTreasure(tier, monsterStrength);
            map.addGuardValue(candidatePosition, finalValue);
        }

        placedTreasures.push_back(candidatePosition);
    }
}

float ObjectPlacer::getModifierForTreasure(int treasureTier, string monsterStrength) {
    int strengthIndex;

    if (monsterStrength == "none") {
        return 0.0f;
    } else if (monsterStrength == "weak") {
        strengthIndex = 0;
    } else if (monsterStrength == "strong") {
        strengthIndex = 2;
    } else {
        strengthIndex = 1; // normal, avg, or a template without a strength
    }

    int clampedTier = clamp(treasureTier, 0, 2);
    return valueOfTreasureModifiers[strengthIndex][clampedTier];
}

void ObjectPlacer::filterCandidates(vector<int3> &candidates, int3 placedObject,
                                    float minDistance) {

    auto neighbors8 = [&](const int3 &p) {
        std::array<int3, 8> out;
        for (int i = 0; i < 8; i++)
            out[i] = p + directions8[i];
        return out;
    };
    // The tile of the object itself can be blocked, the search starts there all the same.
    auto passable = [&](const int3 &p) {
        return p == placedObject || map.getTile(p)->isTileType("FRroG");
    };

    auto sources = vector<int3>{placedObject};

    auto &ctx               = map.getSearchCtx();
    auto possibleCandidates = bfs_collect_depth_xy(ctx, sources, minDistance, neighbors8, passable);

    set<int3> possibleCandidatesSet(possibleCandidates.begin(), possibleCandidates.end());

    candidates.erase(
        remove_if(candidates.begin(), candidates.end(),
                  [&](const int3 &candidate) { return possibleCandidatesSet.count(candidate); }),
        candidates.end());
}

void ObjectPlacer::evaluateCandidates(vector<int3> &candidates, vector<int3> &zoneTiles, int zoneID,
                                      const RNG &rng) {
    int mapWidth               = map.getWidth();
    int mapHeight              = map.getHeight();
    int acceptableBlockedTiles = 5;

    auto neighbors4 = [&](const int3 &p) {
        std::array<int3, 4> out;
        for (int i = 0; i < 4; i++)
            out[i] = p + directions4[i];
        return out;
    };

    vector<vector<int>> tilesTreeCount(mapWidth, vector<int>(mapHeight, 0));
    for (const auto &tilePos : zoneTiles) {
        for (const auto &n : neighbors4(tilePos)) {
            if (map.getTile(n) && map.getTile(n)->isTileType("OBb")) {
                tilesTreeCount[tilePos.x][tilePos.y]++;
            }
        }
    }

    // Free tiles that can be reached while the candidates are not guarded
    auto neighbors8 = [&](const int3 &p) {
        std::array<int3, 8> out;
        for (int i = 0; i < 8; i++)
            out[i] = p + directions8[i];
        return out;
    };
    auto passable = [&](const int3 &p) {
        auto tile = map.getTile(p);
        return tile && tile->getZoneID() == zoneID && !tile->isTileType("BbOT");
    };
    auto &ctx = map.getSearchCtx();
    bfs_claim_xy(ctx, {{2, map.getZoneMap()[zoneID]->getCenter()}}, neighbors8, passable);
    vector<int3> reachableTiles;
    for (const auto &tilePos : zoneTiles) {
        if (!ctx.fresh(ctx.idx(tilePos)))
            reachableTiles.push_back(tilePos);
    }

    // Best first, equal ones in random order
    rng.shuffle(candidates);
    vector<pair<double, int3>> candidatesWithEval;
    for (auto &candidate : candidates) {
        candidatesWithEval.push_back({evalTreasureCandidate(candidate, tilesTreeCount,
                                                            reachableTiles, acceptableBlockedTiles),
                                      candidate});
    }
    stable_sort(
        candidatesWithEval.begin(), candidatesWithEval.end(),
        [](const pair<double, int3> &a, const pair<double, int3> &b) { return a.first > b.first; });

    for (size_t i = 0; i < candidates.size(); i++) {
        candidates[i] = candidatesWithEval[i].second;
    }
}

vector<int3> ObjectPlacer::generateTreasureCandidates(vector<int3> &zoneTiles,
                                                      int minNeighbourTrees) {
    int mapWidth  = map.getWidth();
    int mapHeight = map.getHeight();

    auto neighbors4 = [&](const int3 &p) {
        std::array<int3, 4> out;
        for (int i = 0; i < 4; i++)
            out[i] = p + directions4[i];
        return out;
    };
    auto neighbors8 = [&](const int3 &p) {
        std::array<int3, 8> out;
        for (int i = 0; i < 8; i++)
            out[i] = p + directions8[i];
        return out;
    };
    auto passable = [&](const int3 &p) { return map.getTile(p)->isTileType("F"); };

    vector<int3> tilesWithinTrees;

    vector<vector<bool>> isSource(mapWidth, vector<bool>(mapHeight, false));
    vector<vector<int>> tilesTreeCount(mapWidth, vector<int>(mapHeight, 0));

    for (const auto &tilePos : zoneTiles) {
        bool alreadyPushed      = false;
        int treeCountDiagonal   = 0;
        int treeCountOrthogonal = 0;
        for (const auto &n : neighbors8(tilePos)) {
            if (map.getTile(n) && map.getTile(n)->isTileType("OBb")) {
                if (abs(n.x - tilePos.x) == 1 && abs(n.y - tilePos.y) == 1) {
                    treeCountDiagonal++;
                } else {
                    treeCountOrthogonal++;
                }
                int sumTree = treeCountDiagonal + treeCountOrthogonal * 2;
                if (!alreadyPushed && sumTree >= minNeighbourTrees) {
                    tilesWithinTrees.push_back(tilePos);
                    isSource[tilePos.x][tilePos.y] = true;
                    alreadyPushed                  = true;
                }

                tilesTreeCount[tilePos.x][tilePos.y]++;
            }
        }
    }

    auto sources = tilesWithinTrees;

    auto possibleCandidates =
        bfs_collect_depth_xy(map.getSearchCtx(), sources, 1, neighbors4, passable);
    vector<int3> candidates;
    for (const auto &candidate : possibleCandidates) {
        if (!isSource[candidate.x][candidate.y]) {
            candidates.push_back(candidate);
        }
    }

    return candidates;
}
