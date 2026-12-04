// Copyright Epic Games, Inc. All Rights Reserved.

#include "Inventory/InventorySlotWidget.h"
#include "Inventory/InventoryItem.h"
#include "Components/Image.h"
#include "Components/TextBlock.h"

void UInventorySlotWidget::SetSlot(const FInventorySlot& InSlot)
{
	// 空格：两个控件都要清。只清文本不清图标的话，捡走物品后旧图标会留在格子里
	if (InSlot.IsEmpty())
	{
		if (IconImage)
		{
			IconImage->SetBrushFromTexture(nullptr);
			IconImage->SetVisibility(ESlateVisibility::Hidden);
		}

		if (CountText)
		{
			CountText->SetText(FText::GetEmpty());
		}

		return;
	}

	UInventoryItem* Item = InSlot.Item.Get();
	const bool bHasIcon = Item && Item->Icon;

	if (IconImage)
	{
		if (bHasIcon)
		{
			IconImage->SetBrushFromTexture(Item->Icon);
			IconImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		}
		else
		{
			IconImage->SetVisibility(ESlateVisibility::Hidden);
		}
	}

	if (!CountText)
	{
		return;
	}

	if (bHasIcon)
	{
		// 只有 2 个以上才显示数字：满屏都是「1」会让格子看起来很吵
		CountText->SetText(InSlot.Count > 1 ? FText::AsNumber(InSlot.Count) : FText::GetEmpty());
	}
	else
	{
		// 没有图标就退回文字，否则格子里什么都看不见。
		// DisplayName 留空时用资产名兜底，方便发现哪件物品忘了填名字
		const FString Label = Item->DisplayName.IsEmpty() ? Item->GetName() : Item->DisplayName.ToString();
		CountText->SetText(FText::FromString(FString::Printf(TEXT("%s × %d"), *Label, InSlot.Count)));
	}
}
