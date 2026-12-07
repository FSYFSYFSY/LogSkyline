// Copyright Epic Games, Inc. All Rights Reserved.

#include "Interaction/PickupItem.h"
#include "Blueprint/UserWidget.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/World.h"
#include "Inventory/InventoryComponent.h"
#include "Inventory/InventoryItem.h"
#include "LogSkyline.h"
#include "LogSkylineCharacter.h"

// ============================================================================
//  一、构造与生命周期
// ============================================================================

APickupItem::APickupItem()
{
	// 这个 Actor 没有随时间变化的状态，不需要 Tick
	PrimaryActorTick.bCanEverTick = false;

	// 触发球当根组件：Actor 的位置就是触发球的中心，摆到地上时以它为准
	TriggerSphere = CreateDefaultSubobject<USphereComponent>(TEXT("TriggerSphere"));
	TriggerSphere->InitSphereRadius(140.0f);

	// 只查询不阻挡：角色要能直接走过去，靠重叠事件触发，撞上去会把人顶住
	TriggerSphere->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	TriggerSphere->SetCollisionResponseToAllChannels(ECR_Ignore);
	TriggerSphere->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	TriggerSphere->SetGenerateOverlapEvents(true);

	RootComponent = TriggerSphere;

	// 模型不参与碰撞：真正的交互判定只看触发球，模型歪了也不会影响拾取
	VisualMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("VisualMesh"));
	VisualMesh->SetupAttachment(TriggerSphere);
	VisualMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	// 提示控件：屏幕空间，位置跟着 Actor 走，但在屏幕上永远是固定大小、正对相机
	PromptWidget = CreateDefaultSubobject<UWidgetComponent>(TEXT("PromptWidget"));
	PromptWidget->SetupAttachment(TriggerSphere);
	PromptWidget->SetWidgetSpace(EWidgetSpace::Screen);
	PromptWidget->SetDrawSize(FVector2D(200.0f, 56.0f));
	PromptWidget->SetRelativeLocation(FVector(0.0f, 0.0f, 70.0f));
	PromptWidget->SetVisibility(false);
}

void APickupItem::BeginPlay()
{
	Super::BeginPlay();

	// 重叠事件必须在 BeginPlay 之后才能绑：构造阶段组件还没注册，绑了也不触发
	TriggerSphere->OnComponentBeginOverlap.AddDynamic(this, &APickupItem::HandleBeginOverlap);
	TriggerSphere->OnComponentEndOverlap.AddDynamic(this, &APickupItem::HandleEndOverlap);

	// 提示控件类只能在 BeginPlay 里赋值：构造函数阶段蓝图子类的默认值还没加载完，
	// 那时候读 PromptWidgetClass 一定是空的
	if (PromptWidgetClass)
	{
		PromptWidget->SetWidgetClass(PromptWidgetClass);
	}
	else
	{
		UE_LOG(LogLogSkyline, Warning,
			TEXT("[拾取] %s 未配置 PromptWidgetClass，靠近时不会出现「按 F 拾取」提示（拾取本身仍然可用）"), *GetNameSafe(this));
	}

	// 初始一定是隐藏状态：玩家还没靠近
	PromptWidget->SetVisibility(false);

	if (!ItemDefinition)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[拾取] %s 未配置 ItemDefinition，捡起来会是空物品，去 Details → Pickup 选一个 DA_XXX"), *GetNameSafe(this));
	}
}

// ============================================================================
//  二、重叠回调
// ============================================================================

void APickupItem::HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	// 只认玩家角色。敌人、掉落的武器、任何别的 Pawn 都不该触发拾取提示
	ALogSkylineCharacter* Character = Cast<ALogSkylineCharacter>(OtherActor);
	if (!Character)
	{
		return;
	}

	Character->SetCurrentPickup(this);
}

void APickupItem::HandleEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex)
{
	ALogSkylineCharacter* Character = Cast<ALogSkylineCharacter>(OtherActor);
	if (!Character)
	{
		return;
	}

	// 只有「自己仍是对方当前对象」时才清空：
	// 同时站在两个拾取物里时，离开前一个不该把后一个的登记也抹掉
	if (Character->GetCurrentPickup() == this)
	{
		Character->SetCurrentPickup(nullptr);
	}
}

// ============================================================================
//  三、拾取
// ============================================================================

bool APickupItem::TryPickup(ALogSkylineCharacter* Picker)
{
	if (!Picker)
	{
		return false;
	}

	if (!ItemDefinition)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[拾取] %s 没有物品定义，无法拾取"), *GetNameSafe(this));
		return false;
	}

	UInventoryComponent* Inventory = Picker->GetInventory();
	if (!Inventory)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[拾取] %s 身上没有背包组件"), *GetNameSafe(Picker));
		return false;
	}

	// AddItem 返回的是「没装下几个」，所以 0 才代表全装进去了
	const int32 Remaining = Inventory->AddItem(ItemDefinition, Amount);

	if (Remaining >= Amount)
	{
		// 一个都没装下：物品留在地上，玩家整理完背包还能回来捡
		UE_LOG(LogLogSkyline, Warning,
			TEXT("[拾取] 背包已满，%s x%d 一个都没装进去"), *ItemDefinition->DisplayName.ToString(), Amount);
		return false;
	}

	if (Remaining > 0)
	{
		// 只装下一部分：把剩下的数量写回自己，玩家可以再来一次
		const int32 PickedUp = Amount - Remaining;
		Amount = Remaining;

		UE_LOG(LogLogSkyline, Log,
			TEXT("[拾取] %s 装下 %d 个，地上还剩 %d 个"), *ItemDefinition->DisplayName.ToString(), PickedUp, Amount);
		return false;
	}

	UE_LOG(LogLogSkyline, Log,
		TEXT("[拾取] 拾取 %s x%d"), *ItemDefinition->DisplayName.ToString(), Amount);

	// 先关提示再销毁：销毁后提示控件跟着消失，但这一帧还能被画出来，会闪一下
	SetPromptVisible(false);
	Destroy();

	return true;
}

void APickupItem::SetPromptVisible(bool bVisible)
{
	if (PromptWidget)
	{
		PromptWidget->SetVisibility(bVisible);
	}
}
