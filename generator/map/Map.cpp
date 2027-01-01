#include "./Map.hpp"

Map::Map(const RNG &rng, TemplateInfo templateInfo)
    : rng(rng), templateInfo(templateInfo), searchCtx() {}

pair<int, int> Map::chooseMapSize(int minimumSize, int maximumSize) {
    vector<string> sizes;

    for (int i = minimumSize; i <= maximumSize; i++) {
        if (i == 1 || i == 2)
            sizes.push_back("S");
        else if (i == 4 || i == 8)
            sizes.push_back("M");
        else if (i == 9 || i == 18)
            sizes.push_back("L");
        else if (i == 16 || i == 32)
            sizes.push_back("XL");
    }

    if (sizes.empty()) {
        throw runtime_error("No valid map sizes available for the given range.");
    }

    string mapSize = rng.fork("map size").pick(sizes);

    if (mapSize == "S")
        return {36, 36};
    if (mapSize == "M")
        return {72, 72};
    if (mapSize == "L")
        return {108, 108};
    if (mapSize == "XL")
        return {144, 144};

    throw runtime_error("Invalid map size selected: " + mapSize);
}

Tile *Map::getTile(int3 pos) {
    if (pos.x < 0 || pos.x >= width || pos.y < 0 || pos.y >= height)
        return nullptr;

    return tileMap[pos.y][pos.x].get();
}

string Map::getZoneHash(int zoneID) { return hashMap[zoneID]; }
GroupSettingMap &Map::getGroupSettingMap() { return groupSettingMap; }
HashMap Map::getHashMap() { return hashMap; }
TemplateInfo Map::getTemplateInfo() { return templateInfo; }
const vector<string> &Map::getWarnings() { return warnings; }
const RNG &Map::getRNG() { return rng; }
ZoneMap Map::getZoneMap() { return zoneMap; }
const TileMap &Map::getTileMap() { return tileMap; }
ObjectVector Map::getObjectVector() { return objectVector; }
RoadVector Map::getRoadVector() { return roadVector; }
CreatureVector Map::getCreatureVector() { return creatureVector; }
TreasureVector Map::getTreasureVector() { return treasureVector; }
PandoraBoxVector Map::getPandoraBoxVector() { return pandoraBoxVector; }
MonolithVector Map::getMonolithVector() { return monolithVector; }
const GuardValueVector &Map::getMonolithGuardValues() { return monolithGuardValues; }
GridSearchContext &Map::getSearchCtx() { return searchCtx; }
GuardValueMap Map::getGuardValueMap() { return guardValueMap; }
BuildingCountMap &Map::getBuildingCountMap() { return buildingCountMap; }

int Map::getWidth() { return width; }
int Map::getHeight() { return height; }

void Map::addHash(int zoneID, string hash) { this->hashMap[zoneID] = hash; }
void Map::addZone(shared_ptr<Zone> zone) { this->zoneMap[zone->getZoneID()] = zone; }
void Map::addObject(shared_ptr<Object> object) { this->objectVector.push_back(object); }
void Map::addRoad(shared_ptr<Road> road) { this->roadVector.push_back(road); }
void Map::addCreature(shared_ptr<Creature> creature) { this->creatureVector.push_back(creature); }
void Map::addTreasure(shared_ptr<Treasure> treasure) { this->treasureVector.push_back(treasure); }
void Map::addPandoraBox(shared_ptr<PandoraBox> pandoraBox) {
    this->pandoraBoxVector.push_back(pandoraBox);
}
void Map::addMonoliths(shared_ptr<Object> monolithFrom, shared_ptr<Object> monolithDest,
                       int guardValue) {
    this->monolithVector.push_back({monolithFrom, monolithDest});
    this->monolithGuardValues.push_back(guardValue);
}
void Map::addGuardValue(int3 pos, int value) { this->guardValueMap[pos] = value; }
void Map::warn(const string &text) {
    warnings.push_back(text);
    cerr << "Warning: " << text << "\n";
}

void Map::measureDistances(const int3 &start, int zoneID, int obstacleSteps) {
    auto neighbours = [](const int3 &p) {
        array<int3, 8> out;
        for (int i = 0; i < 8; i++)
            out[i] = p + directions8[i];
        return out;
    };
    auto passable = [&](const int3 &p) {
        auto tile = getTile(p);
        return tile && tile->getZoneID() == zoneID && !tile->isTileType("BT");
    };
    auto cost = [&](const int3 &, const int3 &b) {
        return getTile(b)->isTileType("bO") ? obstacleSteps : 1;
    };
    dijkstra_reachability(searchCtx, start, neighbours, passable, cost);
}

void Map::fixReachability() {
    // Iterate over all zones and check if they are reachable from the starting zone (the one with
    // the town) If not, change the terrain of some tiles to make them reachable This is a simple
    // implementation and can be improved by using a more sophisticated pathfinding algorithm
    auto zoneMap = getZoneMap();
    if (zoneMap.empty()) {
        return;
    }

    unordered_map<int3, int3> monoliths;
    for (const auto &[monolithFrom, monolithDest] : getMonolithVector()) {
        monoliths[monolithFrom->getPosition()] = monolithDest->getPosition();
        monoliths[monolithDest->getPosition()] = monolithFrom->getPosition();
    }

    for (const auto &[zoneID, zone] : zoneMap) {
        int3 center = zone->getCenter();

        int W = getWidth();
        int H = getHeight();

        auto neighbors = [&](const int3 &p) {
            vector<int3> outVec;
            for (int i = 0; i < 8; i++)
                outVec.push_back(p + directions8[i]);

            if (monoliths.find(p) != monoliths.end()) {
                outVec.push_back(monoliths[p]);
            }
            return outVec;
        };
        auto passable = [&](const int3 &p) {
            auto tile = getTile(p);
            if (!tile)
                return false;
            if (tile->getZoneID() != zoneID)
                return false;
            if (tile->isTileType("BT"))
                return false;
            return true;
        };
        auto cost = [&](const int3 &a, const int3 &b) {
            auto tile = getTile(b);
            if (tile->isTileType("FrRoG"))
                return 0;
            return a.distance2DMH(b) + 1;
        };
        auto &ctx = getSearchCtx();
        dijkstra_reachability(ctx, center, neighbors, passable, cost);

        auto objectVector   = getObjectVector();
        auto monolithVector = getMonolithVector();
        auto treasureVector = getTreasureVector();

        auto combinedVector = objectVector;
        combinedVector.insert(combinedVector.end(), treasureVector.begin(), treasureVector.end());
        for (const auto &[monolithFrom, monolithDest] : monolithVector) {
            combinedVector.push_back(monolithFrom);
            combinedVector.push_back(monolithDest);
        }
        for (const auto &[pos, value] : getGuardValueMap()) {
            auto guardObject = Object(pos, "Guard", int3(1, 1, 0));
            combinedVector.push_back(make_shared<Object>(guardObject));
        }

        map<int3, bool> clearedTiles;
        for (auto obj : combinedVector) {
            int3 pos = obj->getPosition();
            if (getTile(pos)->isTileType("T")) {
                pos = pos + obj->getEntryPoint();
            }
            if (getTile(pos)->isTileType("T")) {
                // A blocked entrance is entered from the sides or from below, not from above
                int3 entrance = pos;
                for (int3 step : {int3(0, 1, 0), int3(-1, 1, 0), int3(1, 1, 0), int3(-1, 0, 0),
                                  int3(1, 0, 0)}) {
                    if (reach_dist(ctx, entrance + step) < reach_dist(ctx, pos))
                        pos = entrance + step;
                }
            }
            if (reach_dist(ctx, pos.x, pos.y) == numeric_limits<int>::max()) {
                if (getTile(obj->getPosition())->getZoneID() == zoneID)
                    warn(obj->getName() + " at " + obj->getPosition().toString() +
                         " cannot be reached");
                continue;
            }
            if (reach_dist(ctx, pos.x, pos.y) == 0) {
                continue;
            }
            int distance = reach_dist(ctx, pos.x, pos.y);
            while (distance != 0) {
                auto tile = getTile(pos);
                if (tile->isTileType("bO")) {
                    tile->setTileType(TileType::TILE_FREE);
                }
                clearedTiles[pos] = true;
                pos               = reach_parent(ctx, pos.x, pos.y);
                distance          = reach_dist(ctx, pos.x, pos.y);
            }
        }
        dijkstra_reachability(ctx, center, neighbors, passable, cost);

        for (int j = 0; j < H; j++) {
            for (int i = 0; i < W; i++) {
                int3 pos(i, j, 0);
                if (reach_dist(ctx, pos.x, pos.y) == numeric_limits<int>::max()) {
                    continue;
                }
                if (reach_dist(ctx, pos.x, pos.y) == 0) {
                    continue;
                }
                if (clearedTiles[pos] == true) {
                    continue;
                }

                if (getTile(pos)->isTileType("F")) {
                    getTile(pos)->setTileType(TileType::TILE_OBSTACLE);
                }
            }
        }
    }
}

void Map::initTiles() {
    pair<int, int> width_height =
        chooseMapSize(templateInfo.getMinimumSize(), templateInfo.getMaximumSize());

    width  = width_height.first;
    height = width_height.second;
    searchCtx.resize(width, height);
    tileMap.resize(height, vector<shared_ptr<Tile>>(width));

    for (int i = 0; i < height; i++) {
        for (int j = 0; j < width; j++) {
            tileMap[i][j] = std::make_shared<Tile>();
        }
    }
}

void Map::initMap() { initTiles(); }

void Map::generateMap() {
    if (templateInfo.getDebug() > 0) {
        cerr << "==== SEED: " << rng.getOriginalSeed() << " ====\n";
    }
    initMap();

    ZonePlacer zonePlacer(*this);
    zonePlacer.placeZones();
    zonePlacer.groupZones();

    if (templateInfo.getDebug() > 0) {
        cerr << "Zones placed...\n";
    }

    BorderPlacer borderPlacer(*this);
    borderPlacer.reserveBorderTiles();

    if (templateInfo.getDebug() > 0) {
        cerr << "Borders reserved...\n";
    }

    TerrainPlacer terrainPlacer(*this);
    terrainPlacer.generateNoise();

    if (templateInfo.getDebug() > 0) {
        cerr << "Noise generated...\n";
    }

    TownPlacer townPlacer(*this);
    townPlacer.placeTowns();

    if (templateInfo.getDebug() > 0) {
        cerr << "Towns placed...\n";
    }

    ConnectionPlacer connectionPlacer(*this);
    connectionPlacer.placeRoads();

    if (templateInfo.getDebug() > 0) {
        cerr << "Roads placed...\n";
    }
    connectionPlacer.createMonoliths();

    if (templateInfo.getDebug() > 0) {
        cerr << "Monoliths placed...\n";
    }

    ObjectPlacer objectPlacer(*this);
    // objectPlacer.placeBasicMines(); TODO: decide if we want to place basic mines standalone or
    // not
    objectPlacer.placeMines();

    if (templateInfo.getDebug() > 0) {
        cerr << "Mines placed...\n";
    }
    objectPlacer.placeMineResources();

    if (templateInfo.getDebug() > 0) {
        cerr << "Mine resources placed...\n";
    }
    objectPlacer.placeAnchoredObjects();

    if (templateInfo.getDebug() > 0) {
        cerr << "Anchored objects placed...\n";
    }
    objectPlacer.placeTreasures();

    if (templateInfo.getDebug() > 0) {
        cerr << "Treasures placed...\n";
    }

    GuardPlacer guardPlacer(*this);
    guardPlacer.placeGuards();

    if (templateInfo.getDebug() > 0) {
        cerr << "Guards placed, fixing reachability...\n";
    }

    fixReachability();

    if (templateInfo.getDebug() > 0) {
        cerr << "Reachability fixed, placing borders and obstacles...\n";
    }
    terrainPlacer.placeObstacles();
    borderPlacer.placeBorders();

    if (templateInfo.getDebug() > 0) {
        printRealSizeMap();
        placeDebugObjects();
    }
}

void Map::placeDebugObjects() {
    for (int x = 0; x < width; x++) {
        for (int y = 0; y < height; y++) {
            int3 currentPos(x, y, 0);
            auto currentTilePtr = getTile(currentPos);

            if (currentTilePtr->isTileType("D")) {
                Obstacle obstacle("Pine Trees_Snow", currentPos, "Obstacle");
                auto obstaclePtr = make_shared<Obstacle>(obstacle);
                addObject(obstaclePtr);
            }
        }
    }
}

void Map::fixNeighbourTiles(const int3 &pos, const int3 &size, const vector<string> &realSize,
                            int zoneID, const int3 &offset) {
    auto zoneMap       = getZoneMap();
    string zoneTerrain = zoneMap[zoneID]->getTerrain();

    for (int dx = 0; dx < size.x + offset.x; dx++) {
        for (int dy = 0; dy < size.y + offset.y; dy++) {
            int3 tilePos(pos.x - size.x + dx + 1, pos.y - size.y + dy + 1, pos.z);
            auto tilePtr = getTile(tilePos);

            if (tilePtr == nullptr)
                continue;

            if (offset.x >= 1 && offset.y >= 1 &&
                (dx == size.x + offset.x - 1 || dy == size.y + offset.y - 1)) {
                tilePtr->setTileType(TileType::TILE_RESERVED);
            } else if (dx < size.x && dy < size.y && realSize[dy][dx] == '1') {
                tilePtr->setTileType(TileType::TILE_TAKEN);
            }
            tilePtr->setZoneID(zoneID);
            tilePtr->setTerrain(zoneTerrain);
        }
    }
}

bool Map::checkPlacementConflict(const int3 &pos, const int3 &size, const string &types,
                                 const int3 &offset, bool keepCenterFree) {
    for (int dx = 0; dx < size.x + offset.x; dx++) {
        for (int dy = 0; dy < size.y + offset.y; dy++) {
            int3 tilePos(pos.x - size.x + dx + 1, pos.y - size.y + dy + 1, pos.z);
            auto tilePtr = getTile(tilePos);

            if (tilePtr == nullptr)
                return true;

            if (keepCenterFree && tilePos == zoneMap[tilePtr->getZoneID()]->getCenter()) {
                return true;
            }

            if (tilePtr->isTileType(types)) {
                return true;
            }
        }
    }
    return false;
}

int3 Map::findBestDistributedPosition(const vector<int3> &freeTiles,
                                      const vector<int3> &placedSameObjects,
                                      const vector<int3> &placedAllObjects, const int3 &zoneCenter,
                                      const RNG &rng, float tolerance, int minDistanceRelative,
                                      int minDistanceTotal) {
    if (freeTiles.empty())
        return int3(-1, -1, -1);

    if (placedSameObjects.empty() && placedAllObjects.empty()) {
        // Near the center, or as close to it as possible
        auto distSq = [&](const int3 &pos) {
            int dx = pos.x - zoneCenter.x;
            int dy = pos.y - zoneCenter.y;
            return dx * dx + dy * dy;
        };
        int nearest = numeric_limits<int>::max();
        for (const auto &pos : freeTiles)
            nearest = min(nearest, distSq(pos));
        int thresholdSq = max(8, nearest);

        vector<int3> validCandidates;
        for (const auto &pos : freeTiles) {
            if (distSq(pos) <= thresholdSq)
                validCandidates.push_back(pos);
        }
        return rng.pick(validCandidates);
    }

    int maxMinDistSqRelative = -1;
    int maxMinDistSqTotal    = -1;
    vector<pair<int3, int>> tileDistances;
    tileDistances.reserve(freeTiles.size());

    for (const auto &pos : freeTiles) {
        int minDistToAnyObjectSqRelative = numeric_limits<int>::max();
        int minDistToAnyObjectSqTotal    = numeric_limits<int>::max();

        for (const auto &placedPos : placedSameObjects) {
            int dx     = pos.x - placedPos.x;
            int dy     = pos.y - placedPos.y;
            int distSq = dx * dx + dy * dy;
            if (distSq < minDistToAnyObjectSqRelative) {
                minDistToAnyObjectSqRelative = distSq;
            }
        }

        for (const auto &placedPos : placedAllObjects) {
            int dx     = pos.x - placedPos.x;
            int dy     = pos.y - placedPos.y;
            int distSq = dx * dx + dy * dy;
            if (distSq < minDistToAnyObjectSqTotal) {
                minDistToAnyObjectSqTotal = distSq;
            }
        }

        if (minDistanceTotal > 0 &&
            minDistToAnyObjectSqTotal < minDistanceTotal * minDistanceTotal) {
            continue;
        }

        tileDistances.push_back({pos, minDistToAnyObjectSqRelative});

        if (minDistToAnyObjectSqTotal > maxMinDistSqTotal) {
            maxMinDistSqTotal = minDistToAnyObjectSqTotal;
        }

        if (minDistToAnyObjectSqRelative > maxMinDistSqRelative) {
            maxMinDistSqRelative = minDistToAnyObjectSqRelative;
        }
    }

    if (minDistanceRelative > 0) {
        if (maxMinDistSqRelative < minDistanceRelative * minDistanceRelative) {
            return int3(-1, -1, -1);
        }
    }

    if (minDistanceTotal > 0) {
        if (maxMinDistSqTotal < minDistanceTotal * minDistanceTotal) {
            return int3(-1, -1, -1);
        }
    }
    // At least 1, or a place that is already used could be chosen again
    int thresholdSq = max(1, static_cast<int>(maxMinDistSqRelative * (tolerance * tolerance)));

    vector<int3> validCandidates;
    for (const auto &item : tileDistances) {
        if (item.second >= thresholdSq) {
            validCandidates.push_back(item.first);
        }
    }
    if (validCandidates.empty())
        return int3(-1, -1, -1);

    return rng.pick(validCandidates);
}

void Map::printMap(int debugLevel) {

    if (debugLevel > 2) {
        cerr << "==== Objects ====\n";
        for (auto &object : objectVector) {
            object->printObject();
        }

        cerr << "==== Monoliths ====\n";
        for (auto &monoliths : monolithVector) {
            cerr << "Monolith from ";
            monoliths.first->printObject();
            cerr << "Monolith dest ";
            monoliths.second->printObject();
        }
    }

    cerr << "==== Tiles ====\n";
    for (int i = 0; i < height; i++) {
        for (int j = 0; j < width; j++) {
            TileType tileType = tileMap[i][j]->getTileType();
            switch (tileType) {
            case TileType::TILE_DEBUG:
                printColor(RED, tileTypeToChar(tileType));
                break;
            case TileType::TILE_FREE:
                printColor(GREEN, tileTypeToChar(tileType));
                break;
            case TileType::TILE_OCCUPIED:
                printColor(YELLOW, tileTypeToChar(tileType));
                break;
            case TileType::TILE_RESERVED:
                cerr << tileTypeToChar(tileType);
                break;
            case TileType::TILE_TAKEN:
                printColor(CYAN, tileTypeToChar(tileType));
                break;
            case TileType::TILE_ROAD:
                printColor(MAGENTA, tileTypeToChar(tileType));
                break;
            case TileType::TILE_BORDER_INNER:
                printColor(BLUE, tileTypeToChar(tileType));
                break;
            case TileType::TILE_BORDER_OUTER:
                printColor(BRIGHT_BLUE, tileTypeToChar(tileType));
                break;
            case TileType::TILE_GUARD:
                printColor(RED + BOLD, tileTypeToChar(tileType));
                break;
            case TileType::TILE_OBSTACLE_BODY:
                printColor(RED, tileTypeToChar(tileType));
                break;
            default:
                cerr << tileTypeToChar(tileType);
            }
        }
        cerr << "\n";
    }
}

void Map::printRealSizeMap() {
    cerr << "==== Map after placeObstacles (with realSize shown as 'X') ====\n";
    vector<string> tempMap(height, string(width, '.'));

    for (int i = 0; i < height; i++) {
        for (int j = 0; j < width; j++) {
            tempMap[i][j] = tileTypeToChar(tileMap[i][j]->getTileType());
        }
    }

    for (auto &object : objectVector) {
        int3 pos                       = object->getPosition();
        int3 size                      = object->getSize();
        const vector<string> &realSize = object->getRealSize();

        if (realSize.empty() || (int)realSize.size() != size.y) {
            continue;
        }

        for (int dy = 0; dy < size.y; dy++) {
            if ((int)realSize[dy].size() != size.x)
                continue;

            for (int dx = 0; dx < size.x; dx++) {
                if (realSize[dy][dx] == '1') {
                    int tileX = pos.x - size.x + dx + 1;
                    int tileY = pos.y - size.y + dy + 1;

                    if (tileX >= 0 && tileX < width && tileY >= 0 && tileY < height) {
                        tempMap[tileY][tileX] = 'X';
                    }
                }
            }
        }
    }

    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (tempMap[y][x] == 'X') {
                printColor(RED, 'X');
            } else {
                TileType tileType = tileMap[y][x]->getTileType();
                switch (tileType) {
                case TileType::TILE_FREE:
                    printColor(GREEN, tempMap[y][x]);
                    break;
                case TileType::TILE_OCCUPIED:
                    printColor(YELLOW, tempMap[y][x]);
                    break;
                case TileType::TILE_TAKEN:
                    printColor(CYAN, tempMap[y][x]);
                    break;
                case TileType::TILE_ROAD:
                    printColor(MAGENTA, tempMap[y][x]);
                    break;
                case TileType::TILE_BORDER_INNER:
                    printColor(BLUE, tempMap[y][x]);
                    break;
                case TileType::TILE_BORDER_OUTER:
                    printColor(BRIGHT_BLUE, tempMap[y][x]);
                    break;
                case TileType::TILE_GUARD:
                    printColor(RED, tempMap[y][x]);
                    break;
                case TileType::TILE_OBSTACLE_BODY:
                    printColor(WHITE, tempMap[y][x]);
                    break;
                default:
                    cerr << tempMap[y][x];
                }
            }
        }
        cerr << "\n";
    }
}
