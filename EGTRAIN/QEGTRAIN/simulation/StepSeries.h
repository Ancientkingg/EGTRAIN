#ifndef STEP_SERIES_H
#define STEP_SERIES_H

#include <array>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <vector>

/// One value of a train for each step of a run, like a std::vector of that size. The values are kept in pages of 128 steps. A page
/// whose values are all the same holds that value once, so the steps before a train enters and after it has left take about one
/// eighth of a byte per step instead of 8. Reads give back exactly the value that was written.
///
/// Writing the first step of a page folds the page before it when its values are all the same.
template <typename T>
class StepSeries {
public:
	static constexpr std::size_t kPage = 128;
	using value_type = T;

	/// What a non-const operator[] gives: reads as the value, and writes through to the series.
	class Ref {
	public:
		operator T() const { return static_cast<const StepSeries&>(m_series)[m_index]; }
		Ref& operator=(T value) {
			m_series.set(m_index, value);
			return *this;
		}
		Ref& operator=(const Ref& other) { return *this = static_cast<T>(other); }
		Ref(const Ref&) = default;

	private:
		friend class StepSeries;
		Ref(StepSeries& series, std::size_t index) : m_series(series), m_index(index) {}
		StepSeries& m_series;
		std::size_t m_index;
	};

	class const_iterator {
	public:
		using iterator_category = std::random_access_iterator_tag;
		using value_type = T;
		using difference_type = std::ptrdiff_t;
		using pointer = const T*;
		using reference = T;
		const_iterator() = default;
		T operator*() const { return (*m_series)[m_index]; }
		T operator[](difference_type n) const { return (*m_series)[m_index + n]; }
		const_iterator& operator++() { ++m_index; return *this; }
		const_iterator operator++(int) { auto old = *this; ++m_index; return old; }
		const_iterator& operator--() { --m_index; return *this; }
		const_iterator& operator+=(difference_type n) { m_index += n; return *this; }
		const_iterator& operator-=(difference_type n) { m_index -= n; return *this; }
		friend const_iterator operator+(const_iterator it, difference_type n) { return it += n; }
		friend const_iterator operator-(const_iterator it, difference_type n) { return it -= n; }
		friend difference_type operator-(const const_iterator& a, const const_iterator& b) {
			return static_cast<difference_type>(a.m_index) - static_cast<difference_type>(b.m_index);
		}
		friend bool operator==(const const_iterator& a, const const_iterator& b) { return a.m_index == b.m_index; }
		friend bool operator!=(const const_iterator& a, const const_iterator& b) { return a.m_index != b.m_index; }
		friend bool operator<(const const_iterator& a, const const_iterator& b) { return a.m_index < b.m_index; }

	private:
		friend class StepSeries;
		const_iterator(const StepSeries* series, std::size_t index) : m_series(series), m_index(index) {}
		const StepSeries* m_series = nullptr;
		std::size_t m_index = 0;
	};

	StepSeries() = default;
	StepSeries(std::size_t size, T value) { assign(size, value); }
	StepSeries(const std::vector<T>& values) { assign(values.begin(), values.end()); }
	StepSeries(std::initializer_list<T> values) { assign(values.begin(), values.end()); }
	StepSeries(const StepSeries& other) { *this = other; }
	StepSeries(StepSeries&&) noexcept = default;
	StepSeries& operator=(StepSeries&&) noexcept = default;
	StepSeries& operator=(const StepSeries& other) {
		if (this == &other)
			return *this;
		m_size = other.m_size;
		m_pages.clear();
		m_pages.resize(other.m_pages.size());
		for (std::size_t p = 0; p < m_pages.size(); ++p) {
			m_pages[p].same = other.m_pages[p].same;
			if (other.m_pages[p].values)
				m_pages[p].values = std::make_unique<Values>(*other.m_pages[p].values);
		}
		return *this;
	}

	std::size_t size() const { return m_size; }
	bool empty() const { return m_size == 0; }
	T operator[](std::size_t i) const {
		const Page& page = m_pages[i / kPage];
		return page.values ? (*page.values)[i % kPage] : page.same;
	}
	Ref operator[](std::size_t i) { return Ref(*this, i); }
	T at(std::size_t i) const {
		if (i >= m_size)
			throw std::out_of_range("step");
		return (*this)[i];
	}
	T front() const { return (*this)[0]; }
	T back() const { return (*this)[m_size - 1]; }
	const_iterator begin() const { return {this, 0}; }
	const_iterator end() const { return {this, m_size}; }

	void assign(std::size_t size, T value) {
		m_size = size;
		m_pages.clear();
		m_pages.resize((size + kPage - 1) / kPage);
		for (Page& page : m_pages)
			page.same = value;
	}
	template <typename It, typename = typename std::iterator_traits<It>::iterator_category>
	void assign(It first, It last) {
		assign(static_cast<std::size_t>(std::distance(first, last)), T{});
		for (std::size_t i = 0; first != last; ++first, ++i)
			set(i, *first);
	}
	void resize(std::size_t size, T value = T{}) {
		std::vector<T> values = *this;
		values.resize(size, value);
		assign(values.begin(), values.end());
	}
	void push_back(T value) { resize(m_size + 1, value); }
	void clear() {
		m_size = 0;
		std::vector<Page>().swap(m_pages);
	}
	void shrink_to_fit() {}
	operator std::vector<T>() const { return std::vector<T>(begin(), end()); }

	/// Bytes on the heap.
	std::size_t heapBytes() const {
		std::size_t bytes = m_pages.capacity() * sizeof(Page);
		for (const Page& page : m_pages)
			bytes += page.values ? sizeof(Values) : 0;
		return bytes;
	}

private:
	using Values = std::array<T, kPage>;
	struct Page {
		T same{};
		std::unique_ptr<Values> values;
	};

	void set(std::size_t i, T value) {
		const std::size_t p = i / kPage;
		if (i % kPage == 0 && p > 0)
			fold(m_pages[p - 1]);
		Page& page = m_pages[p];
		if (!page.values) {
			if (sameBits(page.same, value))
				return;
			page.values = std::make_unique<Values>();
			page.values->fill(page.same);
		}
		(*page.values)[i % kPage] = value;
	}
	// Bit for bit, so that -0.0 and 0.0 differ and a NaN equals itself.
	static bool sameBits(T a, T b) { return std::memcmp(&a, &b, sizeof(T)) == 0; }
	static void fold(Page& page) {
		if (!page.values)
			return;
		const T first = (*page.values)[0];
		for (const T value : *page.values)
			if (!sameBits(value, first))
				return;
		page.same = first;
		page.values.reset();
	}

	std::size_t m_size = 0;
	std::vector<Page> m_pages;
};

#endif // STEP_SERIES_H
