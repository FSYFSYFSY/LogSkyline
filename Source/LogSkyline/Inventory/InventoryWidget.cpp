// Copyright Epic Games, Inc. All Rights Reserved.

#include "Inventory/InventoryWidget.h"
#include "Inventory/InventoryComponent.h"
#include "Inventory/InventorySlotWidget.h"
#include "Components/UniformGridPanel.h"
#include "GameFramework/Pawn.h"

// ============================================================================
//  一、生命周期
// ============================================================================

void UInventoryWidget::NativeConstruct()
{
	Super::NativeConstruct();

	BoundInventory = ResolveInventory();

	if (BoundInventory)
	{
		// 背包一变就重画。绑的是动态多播委托，所以 RefreshSlots 必须带 UFUNCTION，
		// 否则 AddDynamic 在运行时会直接断言失败
		BoundInventory->OnInventoryChanged.AddDynamic(this, &UInventoryWidget::RefreshSlots);
	}

	// 首帧先画一次：面板打开时背包里可能已经有东西，不能等下一次变化才显示
	RefreshSlots();
}

void UInventoryWidget::NativeDestruct()
{
	// 必须解绑。面板关掉后组件还持有 this 的话，下一次背包变化会调到已销毁的控件上
	if (BoundInventory)
	{
		BoundInventory->OnInventoryChanged.RemoveDynamic(this, &UInventoryWidget::RefreshSlots);
		BoundInventory = nullptr;
	}

	Super::NativeDestruct();
}

// ============================================================================
//  二、刷新
// ============================================================================

void UInventoryWidget::RefreshSlots()
{
	if (!SlotGrid || !SlotWidgetClass)
	{
		return;
	}

	UInventoryComponent* Inv = BoundInventory ? BoundInventory.Get() : ResolveInventory();
	if (!Inv)
	{
		return;
	}

	const TArray<FInventorySlot>& Slots = Inv->GetSlots();

	// 数量对不上才重建（第一次打开，或运行中改了 SlotCount）。
	// 日常刷新只更新内容 —— 每次都创建 64 个控件会造成没必要的分配和 GC 压力
	if (Cells.Num() != Slots.Num())
	{
		// Columns 若被蓝图填成 0 会让下面的除法直接崩，这里兜一层
		const int32 SafeColumns = FMath::Max(1, Columns);

		SlotGrid->ClearChildren();
		Cells.Reset();

		for (int32 Index = 0; Index < Slots.Num(); ++Index)
		{
			UInventorySlotWidget* Cell = CreateWidget<UInventorySlotWidget>(GetOwningPlayer(), SlotWidgetClass);
			if (!Cell)
			{
				continue;
			}

			// 索引 → 行列：第 Index 格固定落在「第 Index / Columns 行、第 Index % Columns 列」。
			// 这也是为什么背包不能自动排序 —— 一旦排序，所有格子的位置全变
			SlotGrid->AddChildToUniformGrid(Cell, Index / SafeColumns, Index % SafeColumns);
			Cells.Add(Cell);
		}
	}

	for (int32 Index = 0; Index < Cells.Num() && Index < Slots.Num(); ++Index)
	{
		if (Cells[Index])
		{
			Cells[Index]->SetSlot(Slots[Index]);
		}
	}
}

// ============================================================================
//  三、内部工具
// ============================================================================

UInventoryComponent* UInventoryWidget::ResolveInventory() const
{
	if (APawn* OwningPawn = GetOwningPlayerPawn())
	{
		return OwningPawn->FindComponentByClass<UInventoryComponent>();
	}

	return nullptr;
}
