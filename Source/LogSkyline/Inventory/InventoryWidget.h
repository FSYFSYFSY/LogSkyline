// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "InventoryWidget.generated.h"

class UInventoryComponent;
class UInventorySlotWidget;
class UUniformGridPanel;

/**
 * 背包面板：把背包组件里的 64 个槽位画成 8×8 的格子。
 *
 * 数据是单向流动的：
 *   组件内容变化 → 广播 OnInventoryChanged → 本控件重画
 * 面板从不修改数据，所以关掉再打开、按多少遍开关都不会丢东西 ——
 * 数据一直住在 UInventoryComponent 里，控件只是它的一面镜子。
 *
 * 布局由蓝图（WBP_Inventory）提供，C++ 只要求有一个名为 SlotGrid 的均匀网格面板。
 */
UCLASS()
class UInventoryWidget : public UUserWidget
{
	GENERATED_BODY()

private:

	// ========================================================================
	//  一、内部状态
	// ========================================================================

	/** 已创建的格子，顺序与槽位索引一一对应。只在数量变化时重建，之后只更新内容 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInventorySlotWidget>> Cells;

	/** 当前绑定的背包组件。NativeDestruct 里靠它解绑 */
	UPROPERTY(Transient)
	TObjectPtr<UInventoryComponent> BoundInventory;

	/** 从拥有者 Pawn 身上找背包组件。用 FindComponentByClass 而不是 Cast 到具体角色类，
	 *  这样以后 NPC、箱子挂同一个组件也能复用这个面板 */
	UInventoryComponent* ResolveInventory() const;

protected:

	// ========================================================================
	//  二、蓝图控件与配置
	// ========================================================================

	/** 格子容器，由蓝图提供。必须是「均匀网格面板」，C++ 按行列往里塞格子 */
	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UUniformGridPanel> SlotGrid;

	/** 单个格子的控件类（WBP_InventorySlot）。不填就什么都不显示 */
	UPROPERTY(EditDefaultsOnly, Category = "Inventory")
	TSubclassOf<UInventorySlotWidget> SlotWidgetClass;

	/** 每行几格。8 对应 8×8 的背包；改成别的值会重排，但槽位索引与格子的对应关系不变 */
	UPROPERTY(EditDefaultsOnly, Category = "Inventory", meta = (ClampMin = 1, ClampMax = 16))
	int32 Columns = 8;

	// ========================================================================
	//  三、生命周期
	// ========================================================================

	/** 建格子并挂上「背包变化」事件 */
	virtual void NativeConstruct() override;

	/** 解绑事件，避免背包组件还攥着一个已经关掉的面板 */
	virtual void NativeDestruct() override;

	// ========================================================================
	//  四、刷新
	// ========================================================================

	/** 重画所有格子。绑在 OnInventoryChanged 上，动态委托要求它必须是 UFUNCTION */
	UFUNCTION()
	void RefreshSlots();
};
