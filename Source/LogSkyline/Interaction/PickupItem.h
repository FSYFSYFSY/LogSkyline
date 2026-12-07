// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PickupItem.generated.h"

// 前置声明：头文件里只出现指针 / 类模板，不需要完整定义
class UInventoryItem;
class USphereComponent;
class UStaticMeshComponent;
class UWidgetComponent;
class UUserWidget;
class ALogSkylineCharacter;

/**
 *  地上的可拾取物（草药、药水、矿石）。
 *
 *  它只做三件事：
 *    1. 用触发球判断“玩家靠近了没有”，靠近就把自己登记给角色；
 *    2. 靠近时显示「按 F 拾取」的提示控件，离开时隐藏；
 *    3. 被要求拾取时把物品塞进对方背包，塞完了销毁自己。
 *
 *  按键不在这里处理：输入属于角色（SetupPlayerInputComponent 里绑定），
 *  这个类只提供 TryPickup 这个“可以被要求拾取”的入口。
 *  否则每多一个可交互物就要多一份输入绑定，按键冲突会越来越难查。
 *
 *  资产侧只需要填三样：物品定义（DA_HealthPotion）、数量、提示控件类。
 */
UCLASS()
class APickupItem : public AActor
{
	GENERATED_BODY()

private:

	// ========================================================================
	//  一、组件
	// ========================================================================

	/** 触发球，兼作根组件。半径决定“多近算靠近”，默认 140cm，
	 *  比角色胶囊体（半径 42）宽一圈，走过去就能触发，不用贴脸 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<USphereComponent> TriggerSphere;

	/** 地上的模型。用基础球体缩放当占位也行，换成真正的道具网格只要改这个组件 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UStaticMeshComponent> VisualMesh;

	/** 「按 F 拾取」提示。屏幕空间，永远正对相机，大小不随距离变化 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UWidgetComponent> PromptWidget;

protected:

	// ========================================================================
	//  二、配置
	// ========================================================================

	/** 捡起来是什么。指向物品定义资产（DA_XXX），不是背包里的那一份数据 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pickup")
	TObjectPtr<UInventoryItem> ItemDefinition;

	/** 一次捡起几个。上限和背包单格堆叠上限保持一致（99） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pickup", meta = (ClampMin = 1, ClampMax = 99))
	int32 Amount = 1;

	/** 提示控件类。留空时靠近不显示提示，但拾取仍然能用（方便先验功能再补界面） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pickup|UI")
	TSubclassOf<UUserWidget> PromptWidgetClass;

	// ========================================================================
	//  三、生命周期与重叠回调
	// ========================================================================

	virtual void BeginPlay() override;

	/** 玩家进入触发球：把自己登记为对方“当前可交互对象” */
	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	/** 玩家离开触发球：只有自己仍是对方“当前可交互对象”时才清空，
	 *  避免同时站在两个拾取物里时，离开其中一个把另一个也清掉 */
	UFUNCTION()
	void HandleEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex);

public:

	// ========================================================================
	//  构造函数与拾取入口
	// ========================================================================

	APickupItem();

	/** 尝试被拾取。
	 *  返回 true 表示「全部装下并且已经销毁」，false 表示「还留在地上」——
	 *  背包满了、只装下一部分、物品定义为空，都返回 false，
	 *  这样调用方（角色）只需要看返回值就能决定要不要清掉当前可交互对象 */
	UFUNCTION(BlueprintCallable, Category = "Pickup")
	bool TryPickup(ALogSkylineCharacter* Picker);

	/** 显示 / 隐藏提示控件。由角色在切换当前可交互对象时调用，
	 *  保证同一时刻只有一个拾取物在显示提示 */
	void SetPromptVisible(bool bVisible);

	FORCEINLINE UInventoryItem* GetItemDefinition() const { return ItemDefinition; }
};
