#include "InternedId.h"

#include <mutex>
#include <unordered_set>

const std::string* InternedId::emptyText() {
	static const std::string empty;
	return &empty;
}

const std::string* InternedId::intern(const std::string& text) {
	if (text.empty())
		return emptyText();
	// Not freed at exit: static objects may still hold IDs then.
	static std::mutex& mutex = *new std::mutex;
	static std::unordered_set<std::string>& texts = *new std::unordered_set<std::string>;
	const std::lock_guard<std::mutex> lock(mutex);
	return &*texts.insert(text).first;
}
