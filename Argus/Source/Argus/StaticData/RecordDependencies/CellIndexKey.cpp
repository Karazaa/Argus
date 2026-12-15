// Copyright Karazaa. This is a part of an RTS project called Argus.

#include "CellIndexKey.h"

#if !UE_BUILD_SHIPPING
#include "imgui.h"

void FCellIndexKey::DrawImGuiDebug() const
{
	ImGui::Text("X: %d | Y: %d", m_cellXIndex, m_cellYIndex);
}
#endif // !UE_BUILD_SHIPPING