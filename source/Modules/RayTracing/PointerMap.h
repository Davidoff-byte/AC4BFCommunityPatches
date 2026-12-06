#pragma once

#include <Windows.h>

#include <cstdint>
#include <cstdlib>

// Open addressing pointer -> value table. The Debug STL makes unordered_map far too slow for every draw.
template <typename T, uint32_t Bits>
class PointerMap
{
public:
	bool Find(const void* key, T& value)
	{
		AcquireSRWLockShared(&m_Lock);
		bool found = false;

		if (m_Slots)
		{
			for (uint32_t i = Hash(key);; i = (i + 1) & Mask)
			{
				if (m_Slots[i].Key == key)
				{
					value = m_Slots[i].Value;
					found = true;
					break;
				}

				if (!m_Slots[i].Key)
				{
					break;
				}
			}
		}

		ReleaseSRWLockShared(&m_Lock);

		return found;
	}

	// Returns the replaced value's presence
	bool Insert(const void* key, const T& value, T* replaced = nullptr)
	{
		AcquireSRWLockExclusive(&m_Lock);

		if (!m_Slots)
		{
			m_Slots = static_cast<Slot*>(calloc(Capacity, sizeof(Slot)));
		}

		if (m_Used + 1 > Capacity / 4 * 3)
		{
			Rebuild();
		}

		bool existed = false;
		Slot* target = nullptr;

		for (uint32_t i = Hash(key);; i = (i + 1) & Mask)
		{
			Slot& slot = m_Slots[i];

			if (slot.Key == key)
			{
				if (replaced)
				{
					*replaced = slot.Value;
				}

				existed = true;
				target = &slot;
				break;
			}

			if (slot.Key == Tombstone && !target)
			{
				target = &slot;
			}
			else if (!slot.Key)
			{
				if (!target)
				{
					target = &slot;
					m_Used++;
				}

				break;
			}
		}

		target->Key = key;
		target->Value = value;
		m_Count += existed ? 0 : 1;
		ReleaseSRWLockExclusive(&m_Lock);

		return existed;
	}

	bool Remove(const void* key, T& value)
	{
		AcquireSRWLockExclusive(&m_Lock);
		bool found = false;

		if (m_Slots)
		{
			for (uint32_t i = Hash(key);; i = (i + 1) & Mask)
			{
				if (m_Slots[i].Key == key)
				{
					value = m_Slots[i].Value;
					m_Slots[i].Key = Tombstone;
					m_Count--;
					found = true;
					break;
				}

				if (!m_Slots[i].Key)
				{
					break;
				}
			}
		}

		ReleaseSRWLockExclusive(&m_Lock);

		return found;
	}

private:
	static constexpr uint32_t Capacity = 1u << Bits;
	static constexpr uint32_t Mask = Capacity - 1;
	inline static const void* const Tombstone = reinterpret_cast<const void*>(1);

	struct Slot
	{
		const void* Key;
		T Value;
	};

	static uint32_t Hash(const void* key)
	{
		uint32_t value = (uint32_t)(uintptr_t)key;
		value ^= value >> 16;
		value *= 0x7FEB352D;
		value ^= value >> 15;

		return value & Mask;
	}

	// Drops the tombstones. Full of live entries (more than 3/4) it can't help, inserts then still work until the
	// table is completely full, which a 32-bit game can't reach with these sizes.
	void Rebuild()
	{
		Slot* old = m_Slots;
		m_Slots = static_cast<Slot*>(calloc(Capacity, sizeof(Slot)));
		m_Used = 0;

		for (uint32_t i = 0; i < Capacity; i++)
		{
			if (old[i].Key && old[i].Key != Tombstone)
			{
				uint32_t j = Hash(old[i].Key);

				while (m_Slots[j].Key)
				{
					j = (j + 1) & Mask;
				}

				m_Slots[j] = old[i];
				m_Used++;
			}
		}

		free(old);
	}

	SRWLOCK m_Lock = SRWLOCK_INIT;
	Slot* m_Slots = nullptr;
	uint32_t m_Count = 0;
	// Live entries plus tombstones
	uint32_t m_Used = 0;
};
