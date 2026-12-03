// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "InventoryComponent.generated.h"

class UInventoryItem;

/**
 * 背包里的一个格子。
 *
 * 空格用 Item == nullptr 表示，不额外加 bool：
 * 多一个字段就多一处可能和指针不一致的状态（Item 为空但 bool 说有人）。
 */
USTRUCT(BlueprintType)
struct FInventorySlot
{
	GENERATED_BODY()

	/** 这一格放的是哪个物品定义。空指针 = 空格 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Inventory")
	TObjectPtr<UInventoryItem> Item = nullptr;

	/** 这一格有几个。Item 为空时这个值必须是 0 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Inventory")
	int32 Count = 0;

	/** 是否空格 */
	bool IsEmpty() const { return Item == nullptr; }
};

/** 背包内容发生真实改变时广播，UI 绑它刷新，不在组件里直接操作任何控件 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnInventoryChanged);

/**
 * 背包：只回答「我有什么」，不回答「这东西怎么用」。
 *
 * 挂载位置是 ALogSkylineCharacter（所有角色都有），因为假人、NPC 以后也可能要捡东西；
 * 背包自身不关心主人是谁，只维护槽位数组和三条规则（先叠后占格、满了不覆盖、先数后扣）。
 *
 * 刻意不做的事：
 *   - 不创建任何控件（表现层在站 3 的 UUserWidget 里）
 *   - 不使用物品（「喝了回血」要作用到血量，属于角色 / 物品的职责）
 *   - 不自动排序（索引就是格子位置，排序会让玩家记的位置失效）
 */
UCLASS(ClassGroup = (LogSkyline), meta = (BlueprintSpawnableComponent))
class UInventoryComponent : public UActorComponent
{
	GENERATED_BODY()

private:

	// ========================================================================
	//  一、配置
	// ========================================================================

	/** 格子总数。8×8 = 64，界面按 8 列排正好铺满 */
	UPROPERTY(EditAnywhere, Category = "Inventory", meta = (ClampMin = 1, ClampMax = 256))
	int32 SlotCount = 64;

	/** 每格最多叠几个。全物品统一，不放进物品资产里 */
	UPROPERTY(EditAnywhere, Category = "Inventory", meta = (ClampMin = 1, ClampMax = 999))
	int32 MaxStackPerSlot = 99;

	// ========================================================================
	//  二、运行时状态
	// ========================================================================

	/** 槽位数组。索引就是格子编号（0 = 第 1 行第 1 列），长度恒等于 SlotCount */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Inventory", meta = (AllowPrivateAccess = "true"))
	TArray<FInventorySlot> Slots;

	// ========================================================================
	//  三、内部工具
	// ========================================================================

	/** 保证 Slots 长度等于 SlotCount。BeginPlay 之前被调用时兜底：
	 *  角色刚出生就被拾取物碰到，会走到这里，此时数组还是空的 */
	void EnsureSlotsSized();

protected:

	// ========================================================================
	//  四、生命周期
	// ========================================================================

	/** 在这里把槽位数组撑到 SlotCount 长度。
	 *  不放构造函数：SlotCount 是 EditAnywhere，蓝图里的值会覆盖构造函数的初始值 */
	virtual void BeginPlay() override;

public:

	// ========================================================================
	//  五、构造与对外事件
	// ========================================================================

	UInventoryComponent();

	/** 内容真实改变后广播一次，UI 绑它刷新 */
	UPROPERTY(BlueprintAssignable, Category = "Inventory")
	FOnInventoryChanged OnInventoryChanged;

	// ========================================================================
	//  六、查询
	// ========================================================================

	/** 取槽位数组（只读引用）。索引就是格子编号 */
	const TArray<FInventorySlot>& GetSlots() const { return Slots; }

	/** 查某种物品总共有几个。同一种物品可能跨多格，所以是累加 */
	UFUNCTION(BlueprintPure, Category = "Inventory")
	int32 GetItemCount(UInventoryItem* Item) const;

	/** 还有没有空格。注意：返回 false 不代表 AddItem 一定失败 ——
	 *  已有未满的同类格子仍然能叠进去 */
	UFUNCTION(BlueprintPure, Category = "Inventory")
	bool HasFreeSlot() const;

	// ========================================================================
	//  七、修改
	// ========================================================================

	/** 加入物品。返回值 = 没装下的数量（0 表示全部装进去了）。
	 *  返回「剩多少」而不是 bool：拾取物才能区分「一个没装下」和「装了一半」，
	 *  也就才能决定自己是留在原地还是销毁 */
	UFUNCTION(BlueprintCallable, Category = "Inventory")
	int32 AddItem(UInventoryItem* Item, int32 Amount = 1);

	/** 移除物品。数量不够时【一个都不扣】并返回 false —— 先数后扣，
	 *  避免出现「扣了一半发现不够，但又回滚不了」的中间状态 */
	UFUNCTION(BlueprintCallable, Category = "Inventory")
	bool RemoveItem(UInventoryItem* Item, int32 Amount = 1);

	// ========================================================================
	//  八、调试
	// ========================================================================

	/** 把当前背包内容打到 Output Log */
	UFUNCTION(BlueprintCallable, Category = "Inventory")
	void DumpToLog() const;
};
