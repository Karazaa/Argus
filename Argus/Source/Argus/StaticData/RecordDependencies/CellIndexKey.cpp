// Copyright Karazaa. This is a part of an RTS project called Argus.

#include "CellIndexKey.h"
#include "ArgusMath.h"

#if !UE_BUILD_SHIPPING
#include "imgui.h"
#endif // !UE_BUILD_SHIPPING

bool FCellIndexKey::operator<(const FCellIndexKey& other) const
{
	int32 value = (FMath::Abs(m_cellXIndex) + FMath::Abs(m_cellYIndex)) - (FMath::Abs(other.m_cellXIndex) + FMath::Abs(other.m_cellYIndex));

	if (value == 0)
	{
		value = m_cellXIndex - other.m_cellXIndex;
		if (value == 0)
		{
			return m_cellYIndex < other.m_cellYIndex;
		}
	}

	return value < 0;
}

#if !UE_BUILD_SHIPPING
void FCellIndexKey::DrawImGuiDebug() const
{
	ImGui::Text("X: %d | Y: %d", m_cellXIndex, m_cellYIndex);
}
#endif // !UE_BUILD_SHIPPING