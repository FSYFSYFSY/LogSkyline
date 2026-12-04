// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Inventory/InventoryComponent.h"
#include "InventorySlotWidget.generated.h"

class UImage;
class UTextBlock;

/**
 * 背包里的一个格子：只负责「把这一格画出来」。
 *
 * 它不持有数据、不认识背包、也不知道自己是第几格 —— 数据从外面递进来，
 * 画完就结束。这样关掉面板时不会有任何状态留在控件里，重新打开从组件再读一遍即可。
 *
 * 两个控件由蓝图的格子控件（WBP_InventorySlot）提供，变量名必须和下面的成员完全一致，
 * 否则蓝图编译时会报「A widget binding ... is not present」。
 */
UCLASS()
class UInventorySlotWidget : public UUserWidget
{
	GENERATED_BODY()

private:

	// ========================================================================
	//  一、蓝图控件
	// ========================================================================

	/** 物品图标。物品没配图标时整块隐藏，位置留给文字 */
	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UImage> IconImage;

	/** 数量文本。有图标时只显示数字，没图标时退化成「名字 × 数量」 */
	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> CountText;

public:

	// ========================================================================
	//  二、显示
	// ========================================================================

	/** 用一份槽位数据刷新这个格子。空格子会清空图标和文本。
	 *  参数名带 In 前缀是必须的：UWidget 基类有一个成员就叫 Slot，
	 *  同名参数会遮蔽它，而 UE 把警告当错误（C4458） */
	void SetSlot(const FInventorySlot& InSlot);
};
