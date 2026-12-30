#include "./TownPlacer.hpp"

TownPlacer::TownPlacer(Map &map) : map(map) {}

void TownPlacer::placeSpecificTowns(TownSettings townSettings, vector<string> &townTypes,
                                    int zoneID, bool neutral, bool upgraded,
                                    vector<int3> &freeTiles, vector<int3> &placedTowns) {
    int3 offset(1, 1, 0); // the row below and the column to the right stay free
    int3 entrance = Town().getEntryPoint();
    int3 front    = entrance + int3(0, 1, 0);
    int ownership   = neutral ? -1 : townSettings.ownership;
    string townName = neutral ? "Neutral Town" : "Player Town";

    int numberOfTowns = upgraded ? townSettings.minimumCastles : townSettings.minimumTowns;

    int3 zoneCenter = map.getZoneMap()[zoneID]->getCenter();
    string zoneType = map.getZoneMap()[zoneID]->getType();

    vector<int3> placedObjects;
    if (zoneType == "treasure") {
        // For treasure zones treat each border as placed object so every player will have "similar"
        // distance
        for (int x = 0; x < map.getWidth(); x++) {
            for (int y = 0; y < map.getHeight(); y++) {
                int3 tilePos = int3(x, y, 0);
                auto tile    = map.getTile(tilePos);
                if (tile->getZoneID() == zoneID && tile->isTileType("Bb")) {
                    bool onBorder = false;
                    for (int dx = -1; dx <= 1; dx++) {
                        for (int dy = -1; dy <= 1; dy++) {
                            int3 neighboursPos = tilePos + int3(dx, dy, 0);
                            auto neighbourTile = map.getTile(neighboursPos);
                            if (neighbourTile && neighbourTile->getZoneID() != zoneID) {
                                onBorder = true;
                                break;
                            }
                        }
                    }
                    if (onBorder) {
                        placedObjects.push_back(tilePos);
                    }
                }
            }
        }
    }

    for (int i = 0; i < numberOfTowns; i++) {

        // The first town becomes the center of the zone, so it may cover the old center, and it
        // removes the obstacles in its way. The others look for a free entrance first.
        bool first = placedTowns.empty();
        vector<int3> openPlaces, places;
        for (const auto &pos : freeTiles) {
            if (map.checkPlacementConflict(pos, Town().getSize(), "BbTRr", offset, !first))
                continue;
            places.push_back(pos);
            if (map.getTile(pos + front)->isTileType("F"))
                openPlaces.push_back(pos);
        }

        float tolerance = (zoneType == "treasure") ? 0.6f : 0.8f;
        int3 townPos    = map.findBestDistributedPosition(
            first || openPlaces.empty() ? places : openPlaces, placedTowns, placedObjects,
            zoneCenter - entrance, map.getRNG().fork("town position", {zoneID}), tolerance);

        if (map.getTemplateInfo().getDebug() > 1) {
            cerr << "Placing town in zone " << zoneID << " at position " << townPos.toString()
                 << endl;
            cerr << "Size of placedTowns: " << placedTowns.size() << endl;
        }

        // Check if the found position is valid, if not try to find another one
        if (townPos.x == -1) {
            string message = "no room for a town in zone " + to_string(zoneID);
            if (!neutral)
                throw runtime_error(message);
            map.warn(message);
            break;
        }

        auto townTypeEnum = neutral
                                ? getEnumFromNameOrThrow<Faction>(
                                      map.getRNG()
                                          .fork("neutral town faction", {zoneID, upgraded, i})
                                          .pick(townTypes))
                                : map.getZoneMap()[zoneID]->getFaction();

        Town town(townTypeEnum, ownership, upgraded, townPos, townName);
        auto townPtr = make_shared<Town>(town);
        map.addObject(townPtr);

        map.fixNeighbourTiles(townPtr->getPosition(), townPtr->getSize(), townPtr->getRealSize(),
                              zoneID, offset);
        int3 entrancePos = townPtr->getPosition() + townPtr->getEntryPoint();
        map.getTile(entrancePos)->setTileType(TileType::TILE_OCCUPIED);

        placedTowns.push_back(townPtr->getPosition());
    }
}

void TownPlacer::placeTowns() {
    ZoneMap zoneMap = map.getZoneMap();
    int mapWidth    = map.getWidth();
    int mapHeight   = map.getHeight();

    for (auto [zoneID, zone] : zoneMap) {
        string zoneType = zone->getType();

        auto townTypes = map.getTemplateInfo().getZoneById(zoneID).getTownTypes();
        // Remove factions that are not playable in the base game (Cove, Factory, Bulwark, Conflux)
        townTypes.erase(remove_if(townTypes.begin(), townTypes.end(),
                                  [](const string &f) {
                                      return f == "Cove" || f == "Factory" || f == "Bulwark" ||
                                             f == "Conflux";
                                  }),
                        townTypes.end());

        if (townTypes.empty()) {
            townTypes = {"Castle",     "Rampart",    "Tower",   "Inferno",
                         "Necropolis", "Dungeon",    "Stronghold", "Fortress"};
        }

        auto playerTownsSettings  = map.getTemplateInfo().getZoneById(zoneID).getPlayerTowns();
        auto neutralTownsSettings = map.getTemplateInfo().getZoneById(zoneID).getNeutralTowns();

        vector<int3> freeTiles;

        for (int x = 0; x < mapWidth; x++) {
            for (int y = 0; y < mapHeight; y++) {
                int3 pos(x, y, 0);
                auto tile = map.getTile(pos);
                if (tile->getZoneID() == zoneID && tile->isTileType("FO") &&
                    isInside(4, 4, mapWidth - 2, mapHeight - 2, pos)) {
                    freeTiles.push_back(pos);
                }
            }
        }

        vector<int3> placedTowns;
        // Player Castles
        placeSpecificTowns(playerTownsSettings, townTypes, zoneID, false, true, freeTiles,
                           placedTowns);
        // Player Towns
        placeSpecificTowns(playerTownsSettings, townTypes, zoneID, false, false, freeTiles,
                           placedTowns);
        // Neutral Castles
        placeSpecificTowns(neutralTownsSettings, townTypes, zoneID, true, true, freeTiles,
                           placedTowns);
        // Neutral Towns
        placeSpecificTowns(neutralTownsSettings, townTypes, zoneID, true, false, freeTiles,
                           placedTowns);

        if (placedTowns.size() > 0) {
            map.getZoneMap()[zoneID]->setCenter(placedTowns[0] + Town().getEntryPoint());
        }
    }
}
