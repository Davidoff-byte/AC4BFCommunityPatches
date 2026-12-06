#include "Material.h"
#include "FastLoadSerializer.h"

#include <commdlg.h>

#pragma comment(lib, "comdlg32.lib")

int Material::UpdateRenderContextMask()
{
	return Hook::CallClassMethod<int, Material*>(0x008B36F0, this);
}

void Material::UpdateAllProperties()
{
	for (int i = 0; i < this->m_DynamicProperties.m_Descriptors->m_Descriptors.GetSize(); i++)
	{
		DynamicPropertyDescriptor* descriptor = this->m_DynamicProperties.m_Descriptors->m_Descriptors.GetElement(i);

		Hook::CallClassMethod<void, Material*, unsigned int, int>(0x008B12D0, this, descriptor->m_Descriptor.m_PropertyID, 1);
	}

	return;
}

void Material::UpdateProperty(unsigned int propertyID)
{
	Hook::CallClassMethod<void, Material*, unsigned int, int>(0x008B12D0, this, propertyID, 1);

	return;
}

bool TextureSelector::LoadTextureMap()
{
	OPENFILENAMEA ofn;
	char szFile[1024] = { 0 };

	ZeroMemory(&ofn, sizeof(ofn));
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = NULL;
	ofn.lpstrFile = szFile;
	ofn.lpstrFile[0] = '\0';
	ofn.nMaxFile = sizeof(szFile);
	ofn.lpstrFilter = "TextureMap Files\0*.TextureMap\0";
	ofn.nFilterIndex = 1;
	ofn.lpstrFileTitle = NULL;
	ofn.nMaxFileTitle = 0;
	ofn.lpstrInitialDir = NULL;
	ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;

	if (GetOpenFileNameA(&ofn) == TRUE)
	{
		HandleContainer* texture = CustomFastLoadSerializer::FastLoad(szFile);

		if (texture)
		{
			HandleManager* handleManager = HandleManager::GetInstance();
			HandleContainer* oldContainer = m_Texture.m_HandleContainer;

			m_Texture.m_HandleContainer = texture;
			texture->m_HardRefCount++;
			m_OwnerMaterial->UpdateAllProperties();

			handleManager->DecHardRefCount(oldContainer);

			return true;
		}
		else
		{
			return false;
		}
	}
	else
	{
		return false;
	}
}