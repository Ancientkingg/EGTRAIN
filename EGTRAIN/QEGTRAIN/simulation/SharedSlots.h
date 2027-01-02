#ifndef SHARED_SLOTS_H
#define SHARED_SLOTS_H

#include <array>
#include <cstddef>
#include <memory>

/// A fixed array of N numbers that copies share until one of them writes. An array of zeros takes no heap. Reads and writes look
/// like those of a plain array.
template <typename T, std::size_t N>
class SharedSlots {
public:
	class Ref {
	public:
		operator T() const { return static_cast<const SharedSlots&>(m_slots)[m_index]; }
		Ref& operator=(T value) {
			m_slots.set(m_index, value);
			return *this;
		}
		Ref& operator=(const Ref& other) { return *this = static_cast<T>(other); }
		Ref(const Ref&) = default;

	private:
		friend class SharedSlots;
		Ref(SharedSlots& slots, std::size_t index) : m_slots(slots), m_index(index) {}
		SharedSlots& m_slots;
		std::size_t m_index;
	};

	T operator[](std::size_t i) const { return m_values ? (*m_values)[i] : T{}; }
	Ref operator[](std::size_t i) { return Ref(*this, i); }

private:
	void set(std::size_t i, T value) {
		if ((*static_cast<const SharedSlots*>(this))[i] == value)
			return;
		if (!m_values)
			m_values = std::make_shared<std::array<T, N>>(std::array<T, N>{});
		else if (m_values.use_count() > 1)
			m_values = std::make_shared<std::array<T, N>>(*m_values);
		(*m_values)[i] = value;
	}
	std::shared_ptr<std::array<T, N>> m_values;
};

#endif // SHARED_SLOTS_H
