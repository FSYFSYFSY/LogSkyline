// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "InventoryItem.generated.h"

class UTexture2D;

/**
 * 物品分类。
 * 只影响「能不能使用」和界面分组，不影响堆叠规则 ——
 * 堆叠上限是所有物品共用的一个常量（在 UInventoryComponent 上），
 * 所以这里刻意不放 MaxStackSize 字段，避免加物品时多填一个可有可无的东西。
 */
UENUM(BlueprintType)
enum class EItemType : uint8
{
	/** 消耗品：血瓶、卷轴。以后会加「使用后消耗一个」的逻辑 */
	Consumable	UMETA(DisplayName = "消耗品"),

	/** 材料：矿石、草药。只用来计数，不能直接使用 */
	Material	UMETA(DisplayName = "材料")
};

/**
 * 一件物品的「定义」，不是背包里的那一份。
 *
 * 每件物品在编辑器里是一个独立资产（例如 DA_Herb），运行时只读：
 * 背包里存的是「指向这个资产的指针 + 数量」，不会修改资产本身。
 *
 * 所以加一件新物品 = 在 Content 里新建一个资产、填名字和图标，
 * 不改代码、不重新编译。这也是为什么用 UDataAsset 而不是 enum：
 * enum 每加一项都要改代码，而物品是最容易不停增加的内容。
 */
UCLASS(BlueprintType)
class UInventoryItem : public UDataAsset
{
	GENERATED_BODY()

public:

	// ========================================================================
	//  显示信息
	// ========================================================================

	/** 格子和提示框里显示的名字。留空时调试日志会退回资产名，方便发现漏填 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Item")
	FText DisplayName;

	/** 图标。留空时界面画纯色方块兜底，不会报错 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Item")
	TObjectPtr<UTexture2D> Icon;

	/** 分类：消耗品 / 材料 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Item")
	EItemType ItemType = EItemType::Material;

	/** 悬停提示文字，可以多行 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Item", meta = (MultiLine = "true"))
	FText Description;
};
