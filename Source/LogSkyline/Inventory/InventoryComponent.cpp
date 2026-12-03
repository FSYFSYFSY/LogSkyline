// Copyright Epic Games, Inc. All Rights Reserved.

#include "Inventory/InventoryComponent.h"
#include "Inventory/InventoryItem.h"
#include "LogSkyline.h"

namespace
{
	/** 取物品的显示名；没填 DisplayName 时退回资产名，避免日志里出现空字符串难以定位 */
	FString GetItemLabel(const UInventoryItem* Item)
	{
		if (!Item)
		{
			return TEXT("(空)");
		}

		return Item->DisplayName.IsEmpty() ? Item->GetName() : Item->DisplayName.ToString();
	}
}


// ============================================================================
//  一、构造与生命周期
// ============================================================================

UInventoryComponent::UInventoryComponent()
{
	// 背包只在被增删时变化，没有需要每帧更新的东西
	PrimaryComponentTick.bCanEverTick = false;
}

void UInventoryComponent::BeginPlay()
{
	Super::BeginPlay();

	// 槽位长度在这里才最终确定：SlotCount 是 EditAnywhere，
	// 蓝图 CDO 里的值会覆盖构造函数里写的初值
	EnsureSlotsSized();
}

void UInventoryComponent::EnsureSlotsSized()
{
	if (Slots.Num() != SlotCount)
	{
		// 注意：运行中把 SlotCount 改小时，多出来的格子（含里面的物品）会被直接丢弃
		Slots.SetNum(SlotCount);
	}
}


// ============================================================================
//  二、查询
// ============================================================================

int32 UInventoryComponent::GetItemCount(UInventoryItem* Item) const
{
	// 空指针直接返回 0：否则下面的比较会把所有空格都算成“同一种物品”
	if (!IsValid(Item))
	{
		return 0;
	}

	int32 Total = 0;
	for (const FInventorySlot& Slot : Slots)
	{
		if (Slot.Item.Get() == Item)
		{
			Total += Slot.Count;
		}
	}

	return Total;
}

bool UInventoryComponent::HasFreeSlot() const
{
	for (const FInventorySlot& Slot : Slots)
	{
		if (Slot.IsEmpty())
		{
			return true;
		}
	}

	return false;
}


// ============================================================================
//  三、增删
// ============================================================================

int32 UInventoryComponent::AddItem(UInventoryItem* Item, int32 Amount)
{
	// 0) 参数守卫：空物品一旦塞进格子，之后「同类比较」永远不成立，
	//    这个格子再也叠不上东西，表现为“背包莫名少一格”
	if (!IsValid(Item) || Amount <= 0)
	{
		return 0;
	}

	// BeginPlay 之前被调用（角色刚出生就被拾取物碰到）时，这里把数组撑开
	EnsureSlotsSized();

	int32 Remaining = Amount;

	// ① 先补已有的同类未满格。
	//    顺序不能反：先找空格的话，已有 95 个再加 10 个会变成「95 一格 + 10 一格」，
	//    白占一格，玩家一眼就能看出不对
	for (FInventorySlot& Slot : Slots)
	{
		if (Remaining <= 0)
		{
			break;
		}

		if (Slot.Item.Get() != Item || Slot.Count >= MaxStackPerSlot)
		{
			continue;
		}

		const int32 Added = FMath::Min(MaxStackPerSlot - Slot.Count, Remaining);
		Slot.Count += Added;
		Remaining -= Added;
	}

	// ② 还有剩，再占空格。一个空格最多装 MaxStackPerSlot 个，
	//    所以加 200 个会连续占掉多个格子
	for (FInventorySlot& Slot : Slots)
	{
		if (Remaining <= 0)
		{
			break;
		}

		if (!Slot.IsEmpty())
		{
			continue;
		}

		Slot.Item = Item;
		Slot.Count = FMath::Min(MaxStackPerSlot, Remaining);
		Remaining -= Slot.Count;
	}

	// ③ 只有确实改变了内容才广播。一个都没放进去时也通知，界面会白闪一次
	if (Remaining < Amount)
	{
		OnInventoryChanged.Broadcast();
	}

	if (Remaining > 0)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[背包] %s 有 %d 个没装下：格子已满"), *GetItemLabel(Item), Remaining);
	}

	// 返回没装下的数量：0 表示全部进包，调用方据此决定拾取物要不要留下
	return Remaining;
}

bool UInventoryComponent::RemoveItem(UInventoryItem* Item, int32 Amount)
{
	if (!IsValid(Item) || Amount <= 0)
	{
		return false;
	}

	EnsureSlotsSized();

	// ① 先数：不够就一个都不扣。
	//    如果边扣边判断，扣到一半才发现不够，前面的格子已经回不去了
	if (GetItemCount(Item) < Amount)
	{
		UE_LOG(LogLogSkyline, Log, TEXT("[背包] 移除失败：%s 只有 %d 个，不够 %d"), *GetItemLabel(Item), GetItemCount(Item), Amount);
		return false;
	}

	// ② 再扣：同一种物品可能跨多格（叠满 99 会换格），所以一路扣到够为止
	int32 Remaining = Amount;
	for (FInventorySlot& Slot : Slots)
	{
		if (Remaining <= 0)
		{
			break;
		}

		if (Slot.Item.Get() != Item)
		{
			continue;
		}

		const int32 Removed = FMath::Min(Slot.Count, Remaining);
		Slot.Count -= Removed;
		Remaining -= Removed;

		// 扣到 0 必须同时把指针清空，否则会留下「空物品 + 数量 0」的脏格子
		if (Slot.Count <= 0)
		{
			Slot.Item = nullptr;
			Slot.Count = 0;
		}
	}

	OnInventoryChanged.Broadcast();
	return true;
}


// ============================================================================
//  四、调试
// ============================================================================

void UInventoryComponent::DumpToLog() const
{
	int32 UsedSlots = 0;

	// 从 1 开始编号给玩家看：第 1 格比第 0 格好理解
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		const FInventorySlot& Slot = Slots[Index];
		if (Slot.IsEmpty())
		{
			continue;
		}

		++UsedSlots;
		UE_LOG(LogLogSkyline, Log, TEXT("[背包] 第 %d 格：%s × %d"), Index + 1, *GetItemLabel(Slot.Item.Get()), Slot.Count);
	}

	UE_LOG(LogLogSkyline, Log, TEXT("[背包] 共 %d / %d 格在用"), UsedSlots, Slots.Num());
}
