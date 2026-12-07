// Copyright Epic Games, Inc. All Rights Reserved.

#include "LogSkylineCharacter.h"
#include "Engine/World.h"
#include "Engine/LocalPlayer.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/Controller.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputActionValue.h"
#include "LogSkyline.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimMontage.h"
#include "CombatDamageable.h"
#include "Animation/AnimInstance.h"
#include "Blueprint/UserWidget.h"
#include "CombatLifeBar.h"
#include "Engine/DamageEvents.h"
#include "Inventory/InventoryComponent.h"
#include "Inventory/InventoryItem.h"
#include "Inventory/InventoryWidget.h"
#include "Interaction/PickupItem.h"


// ============================================================================
//  一、构造与生命周期
// ============================================================================

ALogSkylineCharacter::ALogSkylineCharacter()
{
	// 胶囊体尺寸：半径 42、半高 96，第三人称角色的标准值
	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.0f);

	// 控制器旋转不带动角色本体，只影响相机（否则转视角时角色会跟着扭）
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	// 角色移动配置：朝移动方向转身，允许蹲下，转身速度 500 度/秒
	GetCharacterMovement()->bOrientRotationToMovement = true;
	// 蹲下开关。项目统一用 GetNavAgentPropertiesRef() 这种写法，直接访问 NavAgentProps 会编译不过
	GetCharacterMovement()->GetNavAgentPropertiesRef().bCanCrouch = true;
	GetCharacterMovement()->RotationRate = FRotator(0.0f, 500.0f, 0.0f);

	// 提示：下面这些移动参数在角色蓝图里也能改，调手感不必重新编译
	GetCharacterMovement()->JumpZVelocity = 500.f;
	GetCharacterMovement()->AirControl = 0.35f;
	GetCharacterMovement()->MaxWalkSpeed = 500.f;
	GetCharacterMovement()->MinAnalogWalkSpeed = 20.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 2000.f;
	GetCharacterMovement()->BrakingDecelerationFalling = 1500.0f;
	GetCharacterMovement()->CrouchedHalfHeight = 40.0f;
	GetCharacterMovement()->MaxWalkSpeedCrouched = 150.0f;


	// 创建弹簧臂：相机吊在身后 400cm，后方有障碍时自动拉近
	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(RootComponent);
	CameraBoom->TargetArmLength = 400.0f;
	CameraBoom->bUsePawnControlRotation = true;

	// 创建跟随相机，挂在弹簧臂末端
	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	FollowCamera->bUsePawnControlRotation = false;

	// 背包：挂在角色上而不是放进角色类里，逻辑独立，以后 NPC / 箱子可以直接复用
	Inventory = CreateDefaultSubobject<UInventoryComponent>(TEXT("Inventory"));

	// 提示：骨骼网格体和动画蓝图在派生的角色蓝图里指定，避免 C++ 里硬引用资产
	// 剑的组件在 ASwordmanCharacter 的构造函数里创建，基础角色身上没有武器
}

void ALogSkylineCharacter::BeginPlay()
{
	Super::BeginPlay();

	// 从满血开始
	CurrentHP = MaxHP;

	// 只有本地玩家才建 HUD：联机时每个客户端都有自己的 PlayerController，但只该建自己那份
	if (!IsLocallyControlled())
	{
		return;
	}

	if (!HUDWidgetClass)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Player] 未配置 HUDWidgetClass，屏幕上看不到血条。去 BP_MyplayerCharacter 的 Class Defaults → Damage → HUD Widget Class 选一个继承 CombatLifeBar 的控件"));
		return;
	}

	HUDWidget = CreateWidget<UCombatLifeBar>(GetWorld(), HUDWidgetClass);

	if (HUDWidget)
	{
		HUDWidget->AddToViewport();
		HUDWidget->SetLifePercentage(1.0f);
	}
}


// ============================================================================
//  二、输入
// ============================================================================

void ALogSkylineCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	// 绑定输入动作
	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent)) {

		// 跳跃：按下起跳，松开停跳。
		// 必须走自己的包装函数，不能直接绑 ACharacter::Jump —— 直接绑就没有任何地方能拦住
		// 攻击 / 拔剑期间的起跳，会出现“连招中途跳起来、根运动把角色带到半空”的错位
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Started, this, &ALogSkylineCharacter::DoJumpStart);
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Completed, this, &ALogSkylineCharacter::DoJumpEnd);

		// 移动
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ALogSkylineCharacter::Move);
		EnhancedInputComponent->BindAction(MouseLookAction, ETriggerEvent::Triggered, this, &ALogSkylineCharacter::Look);

		// 视角（键盘 / 手柄）
		EnhancedInputComponent->BindAction(LookAction, ETriggerEvent::Triggered, this, &ALogSkylineCharacter::Look);

		// 攻击：按下即触发一次，不需要持续按住
		EnhancedInputComponent->BindAction(AttackAction, ETriggerEvent::Started, this, &ALogSkylineCharacter::DoAttack);

		// 蹲下：按下蹲、松开站，和跳跃一样是一对事件。
		// 键位仍然配在 IMC_Default 里，这里只接「动作 → 函数」这一段
		EnhancedInputComponent->BindAction(CrouchAction, ETriggerEvent::Started, this, &ALogSkylineCharacter::DoCrouchStart);
		EnhancedInputComponent->BindAction(CrouchAction, ETriggerEvent::Completed, this, &ALogSkylineCharacter::DoCrouchEnd);

		// 背包：一键切换开 / 关，所以只绑 Started
		EnhancedInputComponent->BindAction(InventoryAction, ETriggerEvent::Started, this, &ALogSkylineCharacter::DoToggleInventory);

		// 交互（拾取）：按下 F 一次。有没有东西可捡由 DoInteract 自己判断，
		// 所以这个动作永远绑着，不需要在靠近 / 离开时动态增删绑定
		EnhancedInputComponent->BindAction(InteractAction, ETriggerEvent::Started, this, &ALogSkylineCharacter::DoInteract);

	}
	else
	{
		UE_LOG(LogLogSkyline, Error, TEXT("'%s' Failed to find an Enhanced Input component! This template is built to use the Enhanced Input system. If you intend to use the legacy system, then you will need to update this C++ file."), *GetNameSafe(this));
	}
}

bool ALogSkylineCharacter::IsActionLocked() const
{
	// 攻击要求角色保持位置与高度稳定：位移由根运动决定，
	// 这期间任何额外的移动 / 跳跃 / 蹲下都会让动画和实际位置对不上。
	// 子类（ASwordmanCharacter）会重写本函数，把换武器的两段时间也一起锁住。
	// 背包面板开着时同理：玩家在看界面，不该还能跳、蹲、拔武器
	return bIsAttacking || bInventoryOpen;
}

bool ALogSkylineCharacter::IsMoveLocked() const
{
	// 只锁地面攻击：地面连招的位移由根运动决定，再叠加移动输入会让角色被推离动画轨迹。
	// 换武器不锁 —— 拔剑 / 收剑是原地动作，空中换武器时还要靠 WASD 控制飘移方向。
	// 空中攻击也不锁 —— 跳跃弧线上把 WASD 掐掉，角色会直接定在半空
	return bIsAttacking && !bIsAirAttacking;
}

void ALogSkylineCharacter::Move(const FInputActionValue& Value)
{
	// 输入是二维向量：X = 左右，Y = 前后
	FVector2D MovementVector = Value.Get<FVector2D>();

	// 转交给公共入口，UI 调用走的也是同一个函数
	DoMove(MovementVector.X, MovementVector.Y);
}

void ALogSkylineCharacter::Look(const FInputActionValue& Value)
{
	// 输入是二维向量：X = 水平偏航，Y = 俯仰
	FVector2D LookAxisVector = Value.Get<FVector2D>();

	// 转交给公共入口
	DoLook(LookAxisVector.X, LookAxisVector.Y);
}

void ALogSkylineCharacter::DoMove(float Right, float Forward)
{
	// 只有攻击期间拒绝移动输入：位移由根运动决定，再叠加输入会把角色推离动画轨迹。
	// 这里刻意用 IsMoveLocked 而不是 IsActionLocked —— 后者还包含换武器，
	// 但拔剑 / 收剑期间玩家仍应能用 WASD 走位，尤其是在空中靠它控制飘移方向
	if (IsMoveLocked())
	{
		return;
	}

	if (GetController() != nullptr)
	{
		// 取控制器朝向，只保留水平分量（Yaw），否则抬头时移动会带向空中
		const FRotator Rotation = GetController()->GetControlRotation();
		const FRotator YawRotation(0, Rotation.Yaw, 0);

		// 前方向
		const FVector ForwardDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);

		// 右方向
		const FVector RightDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

		// 叠加到移动输入
		AddMovementInput(ForwardDirection, Forward);
		AddMovementInput(RightDirection, Right);
	}
}

void ALogSkylineCharacter::DoLook(float Yaw, float Pitch)
{
	if (GetController() != nullptr)
	{
		// 把偏航 / 俯仰交给控制器
		AddControllerYawInput(Yaw);
		AddControllerPitchInput(Pitch);
	}
}

void ALogSkylineCharacter::DoJumpStart()
{
	// 攻击 / 拔剑期间不接受起跳：这两段时间角色的水平位移由动画或原地动作决定，
	// 一旦离地，根运动和落点会完全对不上，收招时角色会卡在半空或直接弹回原点
	if (IsActionLocked())
	{
		return;
	}

	// 触发跳跃
	Jump();
}

void ALogSkylineCharacter::DoJumpEnd()
{
	// 通知引擎停止跳跃
	StopJumping();
}

void ALogSkylineCharacter::DoCrouchStart()
{
	// 和起跳同样的理由：攻击 / 拔剑期间不许改变站姿。
	// 攻击带着根运动往前位移，这时候把胶囊体从站姿高度压成蹲姿高度，
	// 动画里角色的脚和实际碰撞体就会错开，收招还会弹一下
	if (IsActionLocked())
	{
		return;
	}

	// Crouch() 会自己检查头顶空间（空间不够就蹲不下去），不需要这里预判
	Crouch();
}

void ALogSkylineCharacter::DoCrouchEnd()
{
	// 松开就站起来，不看动作锁：否则攻击中松手会被丢掉，
	// 玩家得再按一次 C 才能起身
	UnCrouch();
}

// ----------------------------------------------------------------------------
//  背包界面（由输入驱动，所以留在「输入」这一块里）
// ----------------------------------------------------------------------------

void ALogSkylineCharacter::DoToggleInventory()
{
	if (!InventoryWidgetClass)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[背包] 未配置 InventoryWidgetClass，界面无处创建。去 BP_MyplayerCharacter → 类默认值 → Inventory|UI 选一个 WBP"));
		return;
	}

	// 懒创建：第一次打开才建，之后复用同一个实例。
	// 面板不持有数据，复用不会导致两次打开内容不一致
	if (!InventoryWidget)
	{
		InventoryWidget = CreateWidget<UInventoryWidget>(GetWorld(), InventoryWidgetClass);

		if (!InventoryWidget)
		{
			return;
		}
	}

	// 先记下切换前的状态：等切完再判断，会永远得到同一个结果
	const bool bWasOpen = InventoryWidget->IsInViewport();
	bInventoryOpen = !bWasOpen;

	if (bWasOpen)
	{
		InventoryWidget->RemoveFromParent();
	}
	else
	{
		InventoryWidget->AddToViewport();
	}

	// 开着时屏蔽移动与视角，关掉时恢复。
	// 这里用 Reset + Set 而不是成对传 true / false：引擎的实现是计数器
	// （IgnoreMoveInput += ±1），成对传参一旦漏一次就会永久残留，
	// 之后角色再也走不动，而且很难查
	if (AController* OwningController = GetController())
	{
		OwningController->ResetIgnoreMoveInput();
		OwningController->ResetIgnoreLookInput();

		if (bInventoryOpen)
		{
			OwningController->SetIgnoreMoveInput(true);
			OwningController->SetIgnoreLookInput(true);
		}
	}
}

// ----------------------------------------------------------------------------
//  场景交互（拾取）：同样由输入驱动，留在「输入」这一块里
// ----------------------------------------------------------------------------

void ALogSkylineCharacter::DoInteract()
{
	// 动作锁复用现有的：背包开着、攻击中、换武器中都不该顺手捡东西。
	// 这里不单独写 if (bInventoryOpen)，否则以后加新的锁定条件要改两处
	if (IsActionLocked())
	{
		return;
	}

	APickupItem* Pickup = CurrentPickup.Get();
	if (!IsValid(Pickup))
	{
		// 弱指针在对象被销毁后不会立刻变空，所以这里还要再判一次有效性
		CurrentPickup.Reset();
		return;
	}

	// 只有「全部装下并销毁」才算成功。背包满 / 只装下一部分时，
	// 物品还留在地上，当前可交互对象也要保留，玩家才能再按一次 F
	if (Pickup->TryPickup(this))
	{
		CurrentPickup.Reset();
	}
}

void ALogSkylineCharacter::SetCurrentPickup(APickupItem* InPickup)
{
	if (CurrentPickup.Get() == InPickup)
	{
		return;
	}

	// 先关旧的提示再开新的：两个拾取物挨得近时，屏幕上只该有一个「按 F 拾取」
	if (APickupItem* PreviousPickup = CurrentPickup.Get())
	{
		// 旧的可能刚被销毁（拾取成功后立刻 Destroy），对着待销毁对象调函数会报访问空对象
		if (IsValid(PreviousPickup))
		{
			PreviousPickup->SetPromptVisible(false);
		}
	}

	CurrentPickup = InPickup;

	if (InPickup)
	{
		InPickup->SetPromptVisible(true);
	}
}


// ============================================================================
//  三、攻击与连击
// ============================================================================

bool ALogSkylineCharacter::CanBeginAttack() const
{
	// 基础角色没有装备要切换，平时任何时候都能起手。
	// 持剑角色会重写本函数，把「正在拔剑 / 收剑」也算作不许出招。
	// 背包开着时不出招：面板挡在屏幕上，此时出招玩家看不到自己在做什么
	return !bInventoryOpen;
}

void ALogSkylineCharacter::DoAttack()
{
	// 0) 出招许可：换武器（拔剑 / 收剑）期间不放行，具体规则见 CanBeginAttack
	if (!CanBeginAttack())
	{
		return;
	}

	// 1) 状态守卫：上一次攻击还没结束，就只记下按键时刻，等 CheckCombo 回看
	if (bIsAttacking)
	{
		CachedAttackInputTime = GetWorld()->GetTimeSeconds();
		return;
	}

	// 2) 资源守卫：按姿态挑蒙太奇 —— 地面走连招，空中走空中攻击。
	//    空中这套是独立资源，因为地面连招带根运动，浮空播放会被动画推离落点
	const bool bInAir = GetCharacterMovement()->IsFalling();
	UAnimMontage* MontageToPlay = bInAir ? SelectAirAttackMontage() : SelectComboMontage();

	if (!IsValid(MontageToPlay))
	{
		// 地面拿不到蒙太奇 = 配置遗漏，必须点名；
		// 空中拿不到 = 这个角色本来就没做空中攻击（父类默认返回空），静默返回，
		// 否则每次跳着按 A 都会刷一条警告
		if (!bInAir)
		{
			UE_LOG(LogLogSkyline, Warning, TEXT("[Combo] 当前状态下没有可用的攻击蒙太奇，检查 AttackMontage 是否已指定"));
		}
		return;
	}

	UAnimInstance* AnimInstance = GetMesh()->GetAnimInstance();
	if (!IsValid(AnimInstance))
	{
		return;
	}

	// 3) Montage_Play 返回实际播放时长；返回 0 表示播放失败
	const float Duration = AnimInstance->Montage_Play(MontageToPlay);
	if (Duration <= 0.f)
	{
		return;
	}

	bIsAttacking = true;
	bIsAirAttacking = bInAir;             // 决定这次攻击要不要锁移动（空中不锁）
	ComboCount = 0;
	ActiveComboMontage = MontageToPlay;   // 锁定本次使用的那一套，后续跳段 / 伤害都以它为准

	// 配置自检：数组少于两项时，连招只可能停在第一段，提前在日志里点名，避免静默失效。
	// 空中攻击本来就是单段，不参与这项自检
	if (!bInAir && GetActiveComboSteps().Num() < 2)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Combo] 当前连击配置只有 %d 项，缺少后续 Section，连招会退化为单段"), GetActiveComboSteps().Num());
	}

	// 4) 表现交给蓝图：C++ 只触发事件，蓝图实现音效 / 特效（未实现时为空操作）
	BP_OnAttackStarted();

	// 5) 蒙太奇播完或被中断时自动解锁，不用 Tick、不用定时器
	FOnMontageEnded EndDelegate;
	EndDelegate.BindLambda([this](UAnimMontage*, bool)
	{
		bIsAttacking = false;
		bIsAirAttacking = false;
	});
	AnimInstance->Montage_SetEndDelegate(EndDelegate, MontageToPlay);
}

UAnimMontage* ALogSkylineCharacter::SelectComboMontage() const
{
	// 基础角色只有空手一套。持剑角色会重写本函数，
	// 在持剑时换成剑的连招（并在没配资源时打警告）
	return AttackMontage;
}

UAnimMontage* ALogSkylineCharacter::SelectAirAttackMontage() const
{
	// 基础角色没有空中动作：返回空表示「跳起来按 A 什么也不做」。
	// 与旧版在 DoAttack 开头直接 return 的效果一致，但改成了可替换的口子 ——
	// 有空中动作的角色重写本函数返回自己的蒙太奇，父类流程一行不用改
	return nullptr;
}

const TArray<FComboStepInfo>& ALogSkylineCharacter::GetActiveComboSteps() const
{
	// 基础角色只有一张表。持剑角色会重写本函数，按当前在播的蒙太奇换表，
	// 避免“播剑的动作、算拳的伤害”这种错配
	return ComboSteps;
}

void ALogSkylineCharacter::CheckCombo()
{
	if (bIsAttacking)
	{
		// 回看：这次通知触发前的“窗口时长”内，有没有按下过攻击
		if (GetWorld()->GetTimeSeconds() - CachedAttackInputTime <= ComboInputCacheTimeTolerance)
		{
			CachedAttackInputTime = 0.0f;   // 消费掉，避免同一次按键被用两次
			++ComboCount;

			const TArray<FComboStepInfo>& Steps = GetActiveComboSteps();
			if (ComboCount < Steps.Num())
			{
				const FName NextSection = Steps[ComboCount].SectionName;
				UE_LOG(LogLogSkyline, Log, TEXT("Combo step %d -> %s"), ComboCount, *NextSection.ToString());

				if (UAnimInstance* AnimInstance = GetMesh()->GetAnimInstance())
				{
					// 必须用本次实际在播的那个蒙太奇跳段：传错对象会静默失败，第二刀永远出不来
					AnimInstance->Montage_JumpToSection(NextSection, ActiveComboMontage);
					BP_OnComboStep(ComboCount);
				}
			}
		}
	}
}

float ALogSkylineCharacter::GetDamageForCurrentComboStep() const
{
	// 取本次攻击实际使用的那套配置（空手与持剑都是 1 / 1 / 2）
	const TArray<FComboStepInfo>& Steps = GetActiveComboSteps();

	// 正常情况下 ComboCount 就是当前段的索引
	if (Steps.IsValidIndex(ComboCount))
	{
		return Steps[ComboCount].Damage;
	}

	// 走不到这里才对：连击打完后 ComboCount 会等于段数，而数组下标最大是段数 - 1
	return MeleeDamage;
}


// ============================================================================
//  四、近战判定（ICombatAttacker 接口实现）
// ============================================================================

void ALogSkylineCharacter::DoAttackTrace(FName DamageSourceBone)
{
	// ① 起点：通知指定的骨骼在世界空间的位置（就是蒙太奇里填的 hand_r）
	const FVector TraceStart = GetMesh()->GetSocketLocation(DamageSourceBone);

	// ② 终点：从起点沿角色正前方伸出 MeleeTraceDistance
	const FVector TraceEnd = TraceStart + GetActorForwardVector() * MeleeTraceDistance;

	// ③ 判定形状：一个半径 MeleeTraceRadius 的球，从起点扫到终点
	FCollisionShape Sphere;
	Sphere.SetSphere(MeleeTraceRadius);

	// ④ 只关心两类东西：角色(Pawn) 和 会动的物理物体(WorldDynamic)
	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_Pawn);
	ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);

	// ⑤ 别扫到自己
	FCollisionQueryParams QueryParams;
	QueryParams.AddIgnoredActor(this);

	// ⑥ 扫掠，一次可能撞到多个物体，所以用数组接
	TArray<FHitResult> Hits;
	const bool bHit = GetWorld()->SweepMultiByObjectType(
		Hits, TraceStart, TraceEnd, FQuat::Identity, ObjectParams, Sphere, QueryParams);

	if (!bHit)
	{
		UE_LOG(LogLogSkyline, Log, TEXT("打击: 没扫到任何东西"));
		return;
	}

	// 同一个 Actor 可能有多个碰撞体，扫掠会给每个都返回一条命中；
	// 记一下已经打过的，避免一次挥砍造成多份伤害、冲量翻倍
	TSet<AActor*> AlreadyHit;

	for (const FHitResult& Hit : Hits)
	{
		AActor* HitActor = Hit.GetActor();
		if (!IsValid(HitActor) || AlreadyHit.Contains(HitActor))
		{
			continue;
		}

		// 只有实现了伤害接口的对象才会挨打
		if (ICombatDamageable* Damageable = Cast<ICombatDamageable>(HitActor))
		{
			AlreadyHit.Add(HitActor);

			// 冲量：沿碰撞法线反向推离自己，再叠加一个向上的分量
			const FVector Impulse = (Hit.ImpactNormal * -MeleeKnockbackImpulse)
				+ (FVector::UpVector * MeleeLaunchImpulse);

			// 按当前连击段取伤害：第 1/2 段 1 点，第 3 段 2 点（空手与持剑相同）
			const float StepDamage = GetDamageForCurrentComboStep();
			Damageable->ApplyDamage(StepDamage, this, Hit.ImpactPoint, Impulse);

			UE_LOG(LogLogSkyline, Log, TEXT("打击: %s 受到 %.1f 伤害"), *GetNameSafe(HitActor), StepDamage);
		}
	}

}

void ALogSkylineCharacter::CheckChargedAttack()
{
	// 蓄力攻击暂不使用
}


// ============================================================================
//  五、受击与死亡（ICombatDamageable 接口实现 + 引擎标准伤害入口）
// ============================================================================

float ALogSkylineCharacter::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	// 已经死了就不再处理，避免尸体继续掉血、重复触发 HandleDeath
	if (CurrentHP <= 0.0f)
	{
		return 0.0f;
	}

	// 交给父类：它会按伤害类型做修正，并把 OnTakeAnyDamage 委托广播出去（蓝图里能接）
	const float ActualDamage = Super::TakeDamage(DamageAmount, DamageEvent, EventInstigator, DamageCauser);

	if (ActualDamage <= 0.0f)
	{
		return 0.0f;
	}

	CurrentHP = FMath::Max(0.0f, CurrentHP - ActualDamage);

	// 血条是 HP 的镜像：HP 变一次就同步一次，这是唯一出口
	if (HUDWidget)
	{
		HUDWidget->SetLifePercentage(MaxHP > 0.0f ? CurrentHP / MaxHP : 0.0f);
	}

	UE_LOG(LogLogSkyline, Log, TEXT("[Player] HP %.0f / %.0f"), CurrentHP, MaxHP);

	if (CurrentHP <= 0.0f)
	{
		HandleDeath();
	}

	return ActualDamage;
}

void ALogSkylineCharacter::ApplyDamage(float Damage, AActor* DamageCauser, const FVector& DamageLocation, const FVector& DamageImpulse)
{
	// 走引擎标准伤害管线：扣血、更新血条、判定死亡全在 TakeDamage 里统一处理，
	// 这样以后别人用 UGameplayStatics::ApplyDamage 打玩家也是同一条路径
	FDamageEvent DamageEvent;
	const float ActualDamage = TakeDamage(Damage, DamageEvent, nullptr, DamageCauser);

	if (ActualDamage <= 0.0f)
	{
		return;
	}

	// 受击击退。和模板 ACombatCharacter 一致：往 CharacterMovement 上直接加冲量
	GetCharacterMovement()->AddImpulse(DamageImpulse, true);
}

void ALogSkylineCharacter::HandleDeath()
{
	// 死后不能再移动
	GetCharacterMovement()->DisableMovement();

	// 血条从屏幕上撤掉（保留指针，以后做重生只要重新设回可见）
	if (HUDWidget)
	{
		HUDWidget->SetVisibility(ESlateVisibility::Collapsed);
	}

	UE_LOG(LogLogSkyline, Log, TEXT("[Player] 已死亡"));

	// 状态改完了，把表现交给蓝图（蓝图没实现就是个空实现，不会崩）
	BP_OnDeath();
}

void ALogSkylineCharacter::ApplyHealing(float Healing, AActor* Healer)
{
	// 暂不实现治疗
}

void ALogSkylineCharacter::NotifyDanger(const FVector& DangerLocation, AActor* DangerSource)
{
	// 暂不实现受击预警
}


// ============================================================================
//  六、调试命令（只在 PIE 控制台里有效）
// ============================================================================

void ALogSkylineCharacter::DamageSelf(float Amount)
{
	// 【临时测试】走和真实受击完全相同的链路，用来验证 HUD
	ApplyDamage(Amount, this, GetActorLocation() + FVector(0.0f, 0.0f, 50.0f), FVector::ZeroVector);
}

void ALogSkylineCharacter::AddTestItem(const FString& AssetPath, int32 Amount)
{
	if (!Inventory)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[背包] 角色身上没有背包组件"));
		return;
	}

	if (AssetPath.IsEmpty() || Amount <= 0)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[背包] 用法：AddTestItem <物品资产路径> <数量>，例如 AddTestItem /Game/Myplayer/Items/DA_Herb 5"));
		return;
	}

	// 按路径动态加载：测试命令不能把资产写死，否则每加一种物品都要改代码重编译
	UInventoryItem* Item = LoadObject<UInventoryItem>(nullptr, *AssetPath);
	if (!Item)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[背包] 找不到物品资产：%s（要填 Content 下的路径，例如 /Game/Myplayer/Items/DA_Herb）"), *AssetPath);
		return;
	}

	const int32 Remaining = Inventory->AddItem(Item, Amount);
	UE_LOG(LogLogSkyline, Log, TEXT("[背包] 请求加入 %d 个，没装下 %d 个"), Amount, Remaining);

	// 加完立刻打印一次，省得再敲一次 DumpInventory
	Inventory->DumpToLog();
}

void ALogSkylineCharacter::DumpInventory()
{
	if (Inventory)
	{
		Inventory->DumpToLog();
	}
}

void ALogSkylineCharacter::ToggleInventory()
{
	// 只是给控制台一个入口：没配 IA_Inventory 时也能先看界面
	DoToggleInventory();
}
