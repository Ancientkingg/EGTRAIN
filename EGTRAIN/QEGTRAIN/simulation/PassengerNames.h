#ifndef PASSENGERNAMES_H
#define PASSENGERNAMES_H

#include "simulation/InitialParameters.h"

#include <string>
#include <string_view>
#include <unordered_map>

/// A person's name for the passenger with this ID, "first family", picked from built-in lists of common names by a hash of the
/// ID and the seed. The hash is the same on every platform, so an ID and a seed give the same name everywhere. Names are not
/// unique: two passengers can have the same one.
std::string generatedPassengerName(std::string_view id, unsigned long seed);

/// The names of the passengers of one run: the name that the case gave a passenger, else the generated one for the seed of the
/// run. It keeps only the names that the case gave.
class PassengerNames {
public:
	/// Picks the generated names with kDefaultRandomSeed.
	PassengerNames() = default;
	/// Picks the generated names with this seed.
	explicit PassengerNames(unsigned long seed) : seed_(seed) {}

	/// Gives the passenger with this ID this name instead of the generated one. The first name given to an ID stays.
	void give(const std::string& id, const std::string& name) { given_.try_emplace(id, name); }
	/// The name of the passenger with this ID.
	std::string of(const std::string& id) const;
	/// The seed that the generated names are picked with.
	unsigned long seed() const { return seed_; }

private:
	unsigned long seed_ = kDefaultRandomSeed;			 ///< The seed of the generated names.
	std::unordered_map<std::string, std::string> given_; ///< The names that the case gave, by passenger ID.
};

#endif // PASSENGERNAMES_H
