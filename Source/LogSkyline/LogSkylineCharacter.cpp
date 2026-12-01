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
#include "Components/StaticMeshComponent.h"
#include "Animation/AnimMontage.h"
#include "CombatDamageable.h"
#include "Animation/AnimInstance.h"
#include "Blueprint/UserWidget.h"
#include "CombatLifeBar.h"
#include "Engine/DamageEvents.h"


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

	// 剑：初始挂到骨架的 weapon_back socket 上（就是 spine_03 上那个“剑鞘”挂点）。
	// socket 名写错不会报错，剑会静默落到 Mesh 原点（角色脚下）——看到剑在脚底先回来查名字
	SwordMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SwordMesh"));
	SwordMesh->SetupAttachment(GetMesh(), TEXT("weapon_back"));

	// 剑不参与碰撞：它比胶囊体长得多，开碰撞会卡住角色自己的移动、贴着墙把自己顶出去，
	// 还可能被近战扫掠当成敌人命中。打击判定只靠手骨扫掠，不需要剑身碰撞
	SwordMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SwordMesh->SetGenerateOverlapEvents(false);

	// 提示：骨骼网格体和动画蓝图在派生的角色蓝图里指定，避免 C++ 里硬引用资产
}

void ALogSkylineCharacter::BeginPlay()
{
	Super::BeginPlay();

	// 从满血开始
	CurrentHP = MaxHP;

	// 缓存背剑姿态：这套偏移是你在蓝图里给 SwordMesh 调好的相对变换，
	// 拔剑时会被清零，收剑（或调试切回）要靠这份缓存还原。必须放在下面的早退之前
	if (IsValid(SwordMesh))
	{
		SwordBackTransform = SwordMesh->GetRelativeTransform();
	}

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

	}
	else
	{
		UE_LOG(LogLogSkyline, Error, TEXT("'%s' Failed to find an Enhanced Input component! This template is built to use the Enhanced Input system. If you intend to use the legacy system, then you will need to update this C++ file."), *GetNameSafe(this));
	}
}

bool ALogSkylineCharacter::IsActionLocked() const
{
	// 攻击和拔剑、收剑都要求角色保持位置与高度稳定：攻击的位移由根运动决定，
	// 拔剑 / 收剑是原地动作，两段时间里任何额外的移动 / 跳跃 / 蹲下都会让动画和实际位置对不上
	return bIsAttacking || bIsDrawing || bIsSheathing;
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
	// 攻击 / 拔剑期间不接受移动输入。攻击的动画自带根运动，引擎本来就会丢弃输入，
	// 但拔剑是原地动作、没有根运动，只能在这里挡住，否则会边拔剑边滑步
	if (IsActionLocked())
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


// ============================================================================
//  三、攻击与连击
// ============================================================================

// ---------------------------------------------------------------- 武器：拔剑

void ALogSkylineCharacter::DoDrawWeapon()
{
	// 已经持剑 → 转去收剑：同一个键来回切换，蓝图只需要接一个入口
	if (bIsArmed)
	{
		DoSheathWeapon();
		return;
	}

	// 守卫：正在拔剑 / 收剑、或者正在攻击（攻击不该被拔剑打断）都不触发
	if (bIsDrawing || bIsSheathing || bIsAttacking)
	{
		return;
	}

	if (!IsValid(DrawWeaponMontage))
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 未指定 DrawWeaponMontage，去 BP_MyplayerCharacter 的 Combat → Animation 里指定 AM_DrawWeapon"));
		return;
	}

	UAnimInstance* AnimInstance = IsValid(GetMesh()) ? GetMesh()->GetAnimInstance() : nullptr;
	if (!IsValid(AnimInstance))
	{
		return;
	}

	// 先置状态再播：播失败要回滚，否则角色会一直锁着动不了
	bIsDrawing = true;

	const float Duration = AnimInstance->Montage_Play(DrawWeaponMontage);
	if (Duration <= 0.0f)
	{
		bIsDrawing = false;
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 拔剑蒙太奇播放失败，检查 AM_DrawWeapon 里是否有带 Slot 的动画段"));
		return;
	}

	// 必须在 Montage_Play 之后设委托：Montage_Play 会把上一次的结束委托清空
	FOnMontageEnded EndDelegate;
	EndDelegate.BindUObject(this, &ALogSkylineCharacter::OnDrawWeaponEnded);
	AnimInstance->Montage_SetEndDelegate(EndDelegate, DrawWeaponMontage);

	UE_LOG(LogLogSkyline, Log, TEXT("[Weapon] 开始拔剑（%.2f 秒）"), Duration);
}

void ALogSkylineCharacter::OnDrawWeaponEnded(UAnimMontage* Montage, bool bInterrupted)
{
	bIsDrawing = false;

	// 被打断（死亡、切关卡等）不算拔剑成功：保持空手，剑继续留在背后。
	// 不判断这一项就会出现“剑还在背上，但状态是持剑”的错位
	if (bInterrupted)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 拔剑被中断，保持空手"));
		return;
	}

	bIsArmed = true;
	AttachSwordToSocket(TEXT("weapon_r"));

	UE_LOG(LogLogSkyline, Log, TEXT("[Weapon] 拔剑完成，持剑状态 = 是"));
}

void ALogSkylineCharacter::DoSheathWeapon()
{
	// 守卫：没持剑、正在拔剑 / 收剑、正在攻击，都不触发
	if (!bIsArmed || bIsDrawing || bIsSheathing || bIsAttacking)
	{
		return;
	}

	if (!IsValid(DrawWeaponMontage))
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 未指定 DrawWeaponMontage，收剑无法倒放"));
		return;
	}

	UAnimInstance* AnimInstance = IsValid(GetMesh()) ? GetMesh()->GetAnimInstance() : nullptr;
	if (!IsValid(AnimInstance))
	{
		return;
	}

	// 先置状态再播：播失败要回滚，否则角色会一直锁着动不了
	bIsSheathing = true;

	// 负的播放速率 = 倒放：把拔剑蒙太奇从末帧拉回首帧，视觉上正好是“把剑放回背后”。
	// 注意 Montage_Play 传负速率时返回的是负的时长，所以这里不能用 Duration <= 0 判断失败，
	// 只能播完再看结束回调有没有被打断
	AnimInstance->Montage_Play(DrawWeaponMontage, -1.0f);

	// 倒放必须显式把播放位置拨到末尾，否则它会从第 0 帧往回走，一启动就结束
	AnimInstance->Montage_SetPosition(DrawWeaponMontage, DrawWeaponMontage->GetPlayLength());

	// 委托必须在 Montage_Play 之后设
	FOnMontageEnded EndDelegate;
	EndDelegate.BindUObject(this, &ALogSkylineCharacter::OnSheathWeaponEnded);
	AnimInstance->Montage_SetEndDelegate(EndDelegate, DrawWeaponMontage);

	UE_LOG(LogLogSkyline, Log, TEXT("[Weapon] 开始收剑（倒放 %.2f 秒）"), DrawWeaponMontage->GetPlayLength());
}

void ALogSkylineCharacter::OnSheathWeaponEnded(UAnimMontage* Montage, bool bInterrupted)
{
	bIsSheathing = false;

	// 被打断（死亡、切关卡等）时保持持剑：剑还在手上，状态不能提前改成空手
	if (bInterrupted)
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Weapon] 收剑被中断，保持持剑"));
		return;
	}

	bIsArmed = false;
	AttachSwordToBack();

	UE_LOG(LogLogSkyline, Log, TEXT("[Weapon] 收剑完成，持剑状态 = 否"));
}

void ALogSkylineCharacter::AttachSwordToSocket(FName SocketName)
{
	if (!IsValid(SwordMesh) || !IsValid(GetMesh()))
	{
		return;
	}

	// SnapToTarget 系列会把组件的相对位置和旋转都设成 0（等同于“贴到 socket 原点”），
	// 所以背剑那套偏移不会被带到手上；缩放保持不动，避免剑的大小被改掉
	SwordMesh->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, SocketName);

	// 名错时 AttachToComponent 不会报错，只会把剑静默贴到网格体原点（角色脚下），
	// 表现和“socket 位置算错”一模一样。这里留一条提示，省得下次再从脚底查起
	if (!GetMesh()->DoesSocketExist(SocketName))
	{
		UE_LOG(LogLogSkyline, Warning,
			TEXT("[Weapon] 找不到 socket「%s」，剑会落在网格体原点（角色脚下）。检查骨架或网格体上是否建了这个插槽"),
			*SocketName.ToString());
	}
}

void ALogSkylineCharacter::AttachSwordToBack()
{
	if (!IsValid(SwordMesh) || !IsValid(GetMesh()))
	{
		return;
	}

	// 先用 KeepRelativeTransform 挂回骨架，再把 BeginPlay 缓存的背剑姿势写回去。
	// 少了第二步，剑会停在 socket 原点（贴在脊柱上、朝前戳）
	SwordMesh->AttachToComponent(GetMesh(), FAttachmentTransformRules::KeepRelativeTransform, TEXT("weapon_back"));
	SwordMesh->SetRelativeTransform(SwordBackTransform);
}

void ALogSkylineCharacter::DoAttack()
{
	// 空中目前不出招：地面连招的蒙太奇带根运动，浮空播放会被动画推离落点，
	// 落地时位置和动画完全对不上，收招还会因为 bIsAttacking 未清而僵住。
	// 【以后要加空中攻击】把这里从「拒绝」改成「换成另一套蒙太奇」即可，
	// 具体入口是 SelectComboMontage —— 它本来就是按状态挑动作的函数
	if (GetCharacterMovement()->IsFalling())
	{
		return;
	}

	// 0) 拔剑 / 收剑期间不接受攻击输入：这两个动作不能被出招打断，而且剑的位置还在变化中
	if (bIsDrawing || bIsSheathing)
	{
		return;
	}

	// 1) 状态守卫：上一次攻击还没结束，就只记下按键时刻，等 CheckCombo 回看
	if (bIsAttacking)
	{
		CachedAttackInputTime = GetWorld()->GetTimeSeconds();
		return;
	}

	// 2) 资源守卫：按当前武器状态选出这次该播的蒙太奇
	UAnimMontage* MontageToPlay = SelectComboMontage();
	if (!IsValid(MontageToPlay))
	{
		UE_LOG(LogLogSkyline, Warning, TEXT("[Combo] 当前状态下没有可用的攻击蒙太奇（持剑=%s）"),
			bIsArmed ? TEXT("是") : TEXT("否"));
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
	ComboCount = 0;
	ActiveComboMontage = MontageToPlay;   // 锁定本次使用的那一套，后续跳段 / 伤害都以它为准

	// 配置自检：数组少于两项时，连招只可能停在第一段，提前在日志里点名，避免静默失效
	if (GetActiveComboSteps().Num() < 2)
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
	});
	AnimInstance->Montage_SetEndDelegate(EndDelegate, MontageToPlay);
}

UAnimMontage* ALogSkylineCharacter::SelectComboMontage() const
{
	// 持剑就用刺击那套；没配蒙太奇时明确报错，不要悄悄退回空手（否则配置遗漏很难发现）
	if (bIsArmed)
	{
		if (!IsValid(SwordComboMontage))
		{
			UE_LOG(LogLogSkyline, Warning, TEXT("[Combo] 已持剑但 SwordComboMontage 未指定，请在角色蓝图里指定 AM_SwordCombo"));
			return nullptr;
		}
		return SwordComboMontage;
	}

	return AttackMontage;
}

const TArray<FComboStepInfo>& ALogSkylineCharacter::GetActiveComboSteps() const
{
	// 只有“确实在播持剑蒙太奇”时才用持剑的伤害表，避免蒙太奇和配置错配
	if (IsValid(SwordComboMontage) && ActiveComboMontage == SwordComboMontage)
	{
		return SwordComboSteps;
	}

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
				UE_LOG(LogLogSkyline, Log, TEXT("Combo step %d -> %s (持剑=%s)"), ComboCount, *NextSection.ToString(),
					bIsArmed ? TEXT("是") : TEXT("否"));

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

void ALogSkylineCharacter::ToggleArmed()
{
	// 【调试】有了正式拔剑输入后，这个命令改走同样的流程，
	// 避免出现“状态是持剑、剑却还在背后”的不一致

	if (bIsArmed)
	{
		// 收剑：和按 1 走完全相同的流程，倒放拔剑蒙太奇再挂回背后
		DoSheathWeapon();
		return;
	}

	// 拔剑方向和按 1 完全一致：有动画、期间锁移动与攻击
	DoDrawWeapon();
}
