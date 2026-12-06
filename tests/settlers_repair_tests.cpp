#include <iostream>
#include <stdexcept>

#include "rules/building_repair.h"

namespace {
using namespace settlers;
void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// Ułamek HP z zaokrągleń w starym zapisie to nie uszkodzenie - pełny budynek nie zgłasza naprawy.
void roundingResidueFromOldSaveIsNotDamage() {
    Building house;
    house.alive = house.constructed = true;
    house.type = BuildingType::House;
    house.hp = 319.99664306640625f;   // rzeczywista wartość z zapisu użytkownika
    house.repairBlocked = true;
    normalizeBuildingRepairState(house);
    expect(house.hp == buildingDef(house.type).maxHp, "końcówka obliczeń powinna dać pełne PŻ");
    expect(!house.repairBlocked && !buildingNeedsRepair(house), "pełny dom nie wymaga desek na naprawę");
}

// Prawdziwe uszkodzenie (wyraźnie mniej HP) zachowuje prośbę o naprawę po normalizacji stanu.
void actualDamageKeepsRepairRequest() {
    Building house;
    house.alive = house.constructed = true;
    house.type = BuildingType::House;
    for (const float hp : {119.0f, 319.0f}) {
        house.hp = hp;
        house.repairBlocked = true;
        normalizeBuildingRepairState(house);
        expect(house.hp == hp, "rzeczywistych obrażeń nie wolno zamienić na darmowe leczenie");
        expect(buildingNeedsRepair(house), "rzeczywiste obrażenia muszą kwalifikować budynek do naprawy");
        expect(house.repairBlocked, "brak desek nie znika od samej normalizacji PŻ");
    }
    house.constructed = false;
    expect(!buildingNeedsRepair(house), "plac budowy nie jest zleceniem naprawy");
    house.constructed = true;
    house.alive = false;
    expect(!buildingNeedsRepair(house), "zniszczony budynek nie jest naprawiany");
}
}

// Testy stanu napraw budynków Osadników (wczytane zapisy).
int main() {
    try {
        roundingResidueFromOldSaveIsNotDamage();
        actualDamageKeepsRepairRequest();
        std::cout << "Naprawy budynków: OK\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
