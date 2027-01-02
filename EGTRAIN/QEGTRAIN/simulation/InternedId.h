#ifndef INTERNED_ID_H
#define INTERNED_ID_H

#include <cstddef>
#include <functional>
#include <ostream>
#include <string>
#include <string_view>

/// An ID or a name that is kept once for the process and shared by every copy. A copy takes 8 bytes and no allocation, and two
/// IDs are equal when their pointers are. It converts to const std::string&, so it reads like the std::string that it replaces.
/// The texts stay until the process ends; they are the IDs of the scenes that were opened.
class InternedId {
public:
	InternedId() : m_text(emptyText()) {}
	InternedId(const std::string& text) : m_text(intern(text)) {}
	InternedId(const char* text) : m_text(intern(text)) {}

	InternedId(std::string_view text) : m_text(intern(std::string(text))) {}

	operator const std::string&() const { return *m_text; }
	operator std::string_view() const { return *m_text; }
	const std::string& str() const { return *m_text; }
	bool empty() const { return m_text->empty(); }
	std::size_t size() const { return m_text->size(); }
	std::size_t length() const { return m_text->size(); }
	const char* c_str() const { return m_text->c_str(); }
	char operator[](std::size_t i) const { return (*m_text)[i]; }
	std::size_t find(const std::string& text, std::size_t from = 0) const { return m_text->find(text, from); }
	std::size_t find(char c, std::size_t from = 0) const { return m_text->find(c, from); }
	std::size_t rfind(const std::string& text, std::size_t from = std::string::npos) const { return m_text->rfind(text, from); }
	std::string substr(std::size_t from, std::size_t count = std::string::npos) const { return m_text->substr(from, count); }
	int compare(std::size_t from, std::size_t count, const std::string& text) const { return m_text->compare(from, count, text); }
	void clear() { m_text = emptyText(); }

	friend bool operator==(InternedId a, InternedId b) { return a.m_text == b.m_text; }
	friend bool operator!=(InternedId a, InternedId b) { return a.m_text != b.m_text; }
	friend bool operator==(InternedId a, const std::string& b) { return *a.m_text == b; }
	friend bool operator!=(InternedId a, const std::string& b) { return *a.m_text != b; }
	friend bool operator==(const std::string& a, InternedId b) { return a == *b.m_text; }
	friend bool operator!=(const std::string& a, InternedId b) { return a != *b.m_text; }
	friend bool operator==(InternedId a, const char* b) { return *a.m_text == b; }
	friend bool operator!=(InternedId a, const char* b) { return *a.m_text != b; }
	friend bool operator<(InternedId a, InternedId b) { return *a.m_text < *b.m_text; }
	friend std::string operator+(InternedId a, InternedId b) { return *a.m_text + *b.m_text; }
	friend std::string operator+(InternedId a, const std::string& b) { return *a.m_text + b; }
	friend std::string operator+(const std::string& a, InternedId b) { return a + *b.m_text; }
	friend std::string operator+(InternedId a, const char* b) { return *a.m_text + b; }
	friend std::string operator+(const char* a, InternedId b) { return a + *b.m_text; }
	friend bool operator==(InternedId a, std::string_view b) { return *a.m_text == b; }
	friend bool operator!=(InternedId a, std::string_view b) { return *a.m_text != b; }
	friend std::ostream& operator<<(std::ostream& out, InternedId id) { return out << *id.m_text; }

private:
	static const std::string* intern(const std::string& text);
	static const std::string* emptyText();
	const std::string* m_text;
};

#endif // INTERNED_ID_H
