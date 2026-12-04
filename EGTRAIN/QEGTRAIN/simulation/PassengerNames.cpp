#include "simulation/PassengerNames.h"

#include <array>
#include <cstdint>

namespace {

// Common first names and family names of many origins, in plain ASCII so that they read and sort the same everywhere. The names
// are picked at random, so a full name is no particular person.
constexpr std::array<std::string_view, 337> kFirstNames = {
	"Daan", "Sem", "Lucas", "Levi", "Finn", "Noah", "Bram", "Jesse", "Thijs", "Ruben", "Lars", "Milan", "Stijn", "Joris",
	"Wouter", "Pieter", "Maarten", "Sander", "Jeroen", "Koen", "Niels", "Sanne", "Lotte", "Fleur", "Femke", "Anouk",
	"Iris", "Roos", "Eva", "Lieke", "Floor", "Noor", "Tess", "Sophie", "Julia", "Maud", "Esmee", "Isa", "Marloes", "Ilse",
	"Annelies", "Hanneke", "Wilma", "Joost", "Hendrik", "Gert", "Willem", "Bas", "Tim", "Jasper", "Mirjam", "Lisanne",
	"Marie", "Camille", "Chloe", "Manon", "Lea", "Ines", "Juliette", "Louise", "Margaux", "Pauline", "Mathilde", "Elodie",
	"Celine", "Amelie", "Claire", "Helene", "Nathalie", "Sylvie", "Isabelle", "Brigitte", "Jean", "Pierre", "Louis",
	"Hugo", "Gabriel", "Arthur", "Jules", "Theo", "Antoine", "Nicolas", "Julien", "Mathieu", "Thomas", "Guillaume",
	"Olivier", "Francois", "Philippe", "Yann", "Gwenael", "Erwan", "Loic", "Mael", "Nolwenn", "Gaelle", "Soizic",
	"Morgane", "Yannick", "Ronan", "Tristan", "Bastien", "Maelle", "Enora", "Gwendal", "Giulia", "Francesca", "Chiara",
	"Alessia", "Sofia", "Martina", "Federica", "Valentina", "Elisa", "Giorgia", "Marco", "Luca", "Matteo", "Lorenzo",
	"Alessandro", "Davide", "Simone", "Giuseppe", "Andrea", "Francesco", "Stefano", "Paolo", "Roberto", "Antonio",
	"Giovanni", "Beatrice", "Lukas", "Jonas", "Leon", "Felix", "Maximilian", "Paul", "Elias", "Ben", "Moritz", "Tobias",
	"Florian", "Johannes", "Sebastian", "Stefan", "Michael", "Klaus", "Uwe", "Dieter", "Wolfgang", "Anna", "Lena",
	"Hannah", "Leonie", "Mia", "Emma", "Laura", "Katharina", "Johanna", "Sabine", "Petra", "Ursula", "Monika", "Heike",
	"Birgit", "Greta", "Frieda", "Clara", "Ida", "Oliver", "George", "Harry", "Jack", "Charlie", "Jacob", "Alfie",
	"Henry", "William", "James", "Daniel", "Samuel", "Joseph", "Edward", "Matthew", "Benjamin", "Amelia", "Olivia",
	"Isla", "Ava", "Emily", "Isabella", "Poppy", "Grace", "Ella", "Lily", "Jessica", "Charlotte", "Ruby", "Florence",
	"Alice", "Rosie", "Evie", "Sarah", "Rachel", "Megan", "Lucy", "Martin", "Pablo", "Alejandro", "Alvaro", "Diego",
	"Mario", "Adrian", "Javier", "Sergio", "Carlos", "Manuel", "Raul", "Lucia", "Paula", "Daniela", "Carmen", "Valeria",
	"Marta", "Elena", "Irene", "Alba", "Nerea", "Rocio", "Pilar", "Ana", "Cristina", "Laia", "Jordi", "Iker", "Mads",
	"Rasmus", "Frederik", "Mikkel", "Magnus", "Emil", "Oscar", "Soren", "Jens", "Anders", "Kasper", "Christian", "Morten",
	"Freja", "Karla", "Astrid", "Signe", "Mette", "Camilla", "Line", "Maja", "Josefine", "Nanna", "Sofie", "Mohamed",
	"Youssef", "Amine", "Karim", "Omar", "Fatima", "Yasmina", "Nadia", "Samira", "Leila", "Mehmet", "Emre", "Can", "Elif",
	"Zeynep", "Ayse", "Raj", "Arjun", "Priya", "Anjali", "Wei", "Mei", "Jun", "Hiroshi", "Yuki", "Haruka", "Kenji",
	"Sakura", "Akira", "Aleksander", "Piotr", "Katarzyna", "Agnieszka", "Jakub", "Tomasz", "Zofia", "Joao", "Tiago",
	"Beatriz", "Rui", "Mariana", "Sean", "Niamh", "Aoife", "Ciaran", "Siobhan", "Eoin", "Dimitris", "Eleni", "Nikos",
	"Katerina", "Olga", "Ivan", "Dmitri", "Anastasia", "Kwame", "Amara", "Chidi", "Ngozi", "Tunde", "Minjun", "Jisoo",
	"Aino", "Mikko", "Eero", "Linnea", "Elsa", "Nils", "Sven", "Erik", "Bjorn", "Thiago", "Mateo", "Camila", "Santiago",
	"Noemi", "Yara", "Rayan"};

constexpr std::array<std::string_view, 348> kFamilyNames = {
	"de Jong", "Jansen", "de Vries", "van den Berg", "van Dijk", "Bakker", "Janssen", "Visser", "Smit", "Meijer",
	"de Boer", "Mulder", "de Groot", "Bos", "Vos", "Peters", "Hendriks", "van Leeuwen", "Dekker", "Brouwer", "de Wit",
	"Dijkstra", "Smits", "de Graaf", "van der Meer", "van der Linden", "Kok", "Jacobs", "de Haan", "Vermeulen",
	"van den Heuvel", "van der Veen", "van den Broek", "de Bruijn", "van der Heijden", "Schouten", "van Beek", "Willems",
	"van Vliet", "van de Ven", "Hoekstra", "Maas", "Verhoeven", "Koster", "van Dam", "van der Wal", "Prins", "Blom",
	"Huisman", "Postma", "Martin", "Bernard", "Dubois", "Thomas", "Robert", "Richard", "Petit", "Durand", "Leroy",
	"Moreau", "Simon", "Laurent", "Lefebvre", "Michel", "David", "Bertrand", "Roux", "Vincent", "Fournier", "Morel",
	"Girard", "Andre", "Mercier", "Dupont", "Lambert", "Bonnet", "Legrand", "Garnier", "Faure", "Rousseau", "Blanc",
	"Guerin", "Henry", "Roussel", "Perrin", "Morin", "Clement", "Gauthier", "Dumont", "Fontaine", "Chevalier", "Robin",
	"Masson", "Marchand", "Duval", "Le Goff", "Le Gall", "Le Bihan", "Le Roux", "Le Guen", "Le Floch", "Le Corre",
	"Le Meur", "Le Bras", "Le Moal", "Guillou", "Tanguy", "Kerboul", "Le Duff", "Riou", "Le Cam", "Jaouen", "Morvan",
	"Quere", "Le Gac", "Hamon", "Prigent", "Le Berre", "Cozic", "Le Calvez", "Rossi", "Russo", "Ferrari", "Esposito",
	"Bianchi", "Romano", "Colombo", "Ricci", "Marino", "Greco", "Bruno", "Gallo", "Conti", "De Luca", "Mancini", "Costa",
	"Giordano", "Rizzo", "Lombardi", "Moretti", "Barbieri", "Fontana", "Santoro", "Mariani", "Rinaldi", "Caruso",
	"Ferrara", "Galli", "Martini", "Leone", "Schmidt", "Schneider", "Fischer", "Weber", "Meyer", "Wagner", "Becker",
	"Schulz", "Hoffmann", "Schaefer", "Koch", "Bauer", "Richter", "Klein", "Wolf", "Schroeder", "Neumann", "Schwarz",
	"Zimmermann", "Braun", "Krueger", "Hartmann", "Lange", "Schmitt", "Werner", "Schmitz", "Krause", "Meier", "Lehmann",
	"Mueller", "Smith", "Jones", "Williams", "Taylor", "Brown", "Davies", "Evans", "Wilson", "Johnson", "Roberts",
	"Robinson", "Wright", "Thompson", "White", "Walker", "Hughes", "Edwards", "Green", "Hall", "Wood", "Harris", "Lewis",
	"Jackson", "Clarke", "Turner", "Hill", "Scott", "Cooper", "Morris", "Ward", "Moore", "King", "Watson", "Baker",
	"Harrison", "Morgan", "Young", "Garcia", "Rodriguez", "Gonzalez", "Fernandez", "Lopez", "Martinez", "Sanchez",
	"Perez", "Gomez", "Jimenez", "Ruiz", "Hernandez", "Diaz", "Moreno", "Munoz", "Alvarez", "Romero", "Alonso",
	"Gutierrez", "Navarro", "Torres", "Dominguez", "Vazquez", "Ramos", "Gil", "Ramirez", "Serrano", "Blanco", "Molina",
	"Castillo", "Ortega", "Delgado", "Rubio", "Iglesias", "Nielsen", "Jensen", "Hansen", "Pedersen", "Andersen",
	"Christensen", "Larsen", "Sorensen", "Rasmussen", "Jorgensen", "Petersen", "Madsen", "Kristensen", "Olsen", "Thomsen",
	"Christiansen", "Poulsen", "Johansen", "Moller", "Mortensen", "Knudsen", "Lund", "Holm", "Mikkelsen", "Frederiksen",
	"Nowak", "Kowalski", "Wisniewski", "Wojcik", "Kaminski", "Lewandowski", "Silva", "Santos", "Ferreira", "Pereira",
	"Oliveira", "Rodrigues", "Yilmaz", "Kaya", "Demir", "Sahin", "Celik", "Yildiz", "El Amrani", "Benali", "Haddad",
	"Bouzid", "Mansouri", "Khan", "Singh", "Sharma", "Kumar", "Gupta", "Patel", "Wang", "Zhang", "Liu", "Chen", "Yang",
	"Huang", "Tanaka", "Suzuki", "Takahashi", "Watanabe", "Ito", "Kim", "Lee", "Park", "Choi", "Nguyen", "Tran", "Pham",
	"Murphy", "Kelly", "O'Brien", "Byrne", "Ryan", "O'Connor", "Walsh", "Papadopoulos", "Georgiou", "Ivanov", "Petrov",
	"Novak", "Horvat", "Kovacs", "Nagy", "Virtanen", "Korhonen", "Johansson", "Andersson", "Karlsson", "Lindberg",
	"Okafor", "Mensah", "Adeyemi", "Mwangi"};

// FNV-1a over the bytes of the text: the same value on every platform, unlike std::hash.
std::uint64_t fnv1a(std::string_view text) {
	std::uint64_t hash = 14695981039346656037ULL;
	for (const char c : text) {
		hash ^= static_cast<unsigned char>(c);
		hash *= 1099511628211ULL;
	}
	return hash;
}

// The finaliser of splitmix64, which spreads every bit of the input over the output.
std::uint64_t mix(std::uint64_t value) {
	value += 0x9E3779B97F4A7C15ULL;
	value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
	value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
	return value ^ (value >> 31);
}

} // namespace

std::string generatedPassengerName(std::string_view id, unsigned long seed) {
	const std::uint64_t hash = mix(fnv1a(id) ^ mix(seed));
	const std::string_view first = kFirstNames[(hash >> 32) % kFirstNames.size()];
	const std::string_view family = kFamilyNames[(hash & 0xFFFFFFFFULL) % kFamilyNames.size()];
	std::string name;
	name.reserve(first.size() + 1 + family.size());
	name.append(first).append(1, ' ').append(family);
	return name;
}

std::string PassengerNames::of(const std::string& id) const {
	if (!given_.empty()) {
		const auto found = given_.find(id);
		if (found != given_.end())
			return found->second;
	}
	return generatedPassengerName(id, seed_);
}
