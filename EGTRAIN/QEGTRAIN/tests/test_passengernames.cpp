// The names of passengers (simulation/PassengerNames.h): a generated name depends on the ID and the seed only, and a name that the
// case gives replaces it.

#include "simulation/PassengerNames.h"

#include <QTest>

#include <set>
#include <string>

class TestPassengerNames : public QObject {
	Q_OBJECT

private slots:
	void sameIdAndSeedGiveTheSameName();
	void anotherSeedUsuallyGivesAnotherName();
	void nameIsAFirstAndAFamilyName();
	void givenNameReplacesTheGeneratedOne();
};

// The name is a pure function of the ID and the seed, the same on every platform: the pinned names fail when the hash or the lists
// change, which would rename the passengers of every case.
void TestPassengerNames::sameIdAndSeedGiveTheSameName() {
	QCOMPARE(generatedPassengerName("15:1", kDefaultRandomSeed), generatedPassengerName("15:1", kDefaultRandomSeed));
	QCOMPARE(generatedPassengerName("15:1", kDefaultRandomSeed), std::string("Gwendal Bos"));
	QCOMPARE(generatedPassengerName("supervisor-od:Tregonneau_Squiffiec>Brelidy-Plouec#2", 42), std::string("Fatima Lopez"));
	QCOMPARE(PassengerNames(42).of("b1"), generatedPassengerName("b1", 42));
	QCOMPARE(PassengerNames().of("b1"), generatedPassengerName("b1", kDefaultRandomSeed));
}

// Two seeds name most passengers differently, and the names of many passengers vary.
void TestPassengerNames::anotherSeedUsuallyGivesAnotherName() {
	int differ = 0;
	std::set<std::string> names;
	for (int number = 0; number < 1000; ++number) {
		const std::string id = "slice:A>B#" + std::to_string(number);
		differ += generatedPassengerName(id, 1) != generatedPassengerName(id, 2) ? 1 : 0;
		names.insert(generatedPassengerName(id, 1));
	}
	QVERIFY2(differ > 990, std::to_string(differ).c_str());
	QVERIFY2(names.size() > 900, std::to_string(names.size()).c_str());
}

// A generated name is a first name, a space and a family name, in printable ASCII without a tab or a line break.
void TestPassengerNames::nameIsAFirstAndAFamilyName() {
	for (int number = 0; number < 1000; ++number) {
		const std::string name = generatedPassengerName(std::to_string(number), 7);
		const std::size_t space = name.find(' ');
		QVERIFY(space != std::string::npos && space > 0 && space + 1 < name.size());
		for (const char c : name)
			QVERIFY2(c >= ' ' && c <= '~', name.c_str());
	}
}

// A name that the case gives wins over the generated one; the first name given to an ID stays.
void TestPassengerNames::givenNameReplacesTheGeneratedOne() {
	PassengerNames names(3);
	names.give("a", "Ann de Wit");
	names.give("a", "Other Name");
	QCOMPARE(names.of("a"), std::string("Ann de Wit"));
	QCOMPARE(names.of("b"), generatedPassengerName("b", 3));
	QCOMPARE(names.seed(), 3UL);
}

QTEST_APPLESS_MAIN(TestPassengerNames)
#include "test_passengernames.moc"
