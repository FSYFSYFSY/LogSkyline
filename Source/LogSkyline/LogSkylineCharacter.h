// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Logging/LogMacros.h"
#include "CombatAttacker.h"
#include "CombatDamageable.h"
#include "LogSkylineCharacter.generated.h"

// 前置声明：头文件里只用到这些类型的指针，不需要完整定义，避免 include 扩散
class USpringArmComponent;
class UCameraComponent;
class UInputAction;
class UAnimMontage;
class UCombatLifeBar;
class UInventoryComponent;
class UInventoryWidget;
class APickupItem;
struct FInputActionValue;

/**
 * 连招里单段的配置。
 * 数组下标 = 第几段；SectionName 指向蒙太奇里的段落，Damage 是这一段打出的伤害。
 */
USTRUCT(BlueprintType)
struct FComboStepInfo
{
	GENERATED_BODY()

	/** 蒙太奇里的 Section 名。第 0 项是起手段，不参与跳段 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Combo")
	FName SectionName;

	/** 这一段的伤害 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Combo", meta = (ClampMin = 0, ClampMax = 100))
	float Damage = 1.0f;
};


DECLARE_LOG_CATEGORY_EXTERN(LogTemplateCharacter, Log, All);

/**
 *  可被玩家操控的第三人称角色（空手基础版）。
 *  自带环绕相机、空手连招、受击与血量；持剑的部分在 ASwordmanCharacter。
 *
 *  本文件的排版约定（加新成员时照此归位）：
 *    private   → 纯内部组件，蓝图只需要只读
 *    protected → 配置项、运行时状态、内部函数（蓝图子类等价于 C++ 派生类，所以蓝图能访问）
 *    public    → 构造函数、输入 API、接口实现、调试命令
 *  每个访问块内部再按功能分小节，小节之间用分隔横幅隔开。
 */
UCLASS(abstract)
class ALogSkylineCharacter : public ACharacter, public ICombatAttacker, public ICombatDamageable
{
	GENERATED_BODY()

private:

	// ========================================================================
	//  组件
	// ========================================================================

	/** 弹簧臂：把相机吊在角色身后，后方有墙时自动缩短臂长 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	USpringArmComponent* CameraBoom;

	/** 跟随相机 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	UCameraComponent* FollowCamera;

	/** 背包。挂在父类上，所以假人、以后的 NPC 也能有；
	 *  背包自身不关心主人是谁，只管槽位数组和增删规则。
	 *  用 TObjectPtr 是 UE5 的写法（上面两个组件是模板留下的裸指针，两者都能被 GC 追踪） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UInventoryComponent> Inventory;

protected:

	// ========================================================================
	//  一、输入
	// ========================================================================

	/** 跳跃 */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* JumpAction;

	/** 移动 */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* MoveAction;

	/** 视角（键盘 / 手柄右摇杆） */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* LookAction;

	/** 视角（鼠标） */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* MouseLookAction;

	/** 普攻 */
	UPROPERTY(EditDefaultsOnly, Category = "Combat|Input")
	UInputAction* AttackAction;

	/** 蹲下。按下蹲、松开站：和跳跃一样由两个事件分别驱动，
	 *  所以在 C++ 里占两个函数（DoCrouchStart / DoCrouchEnd） */
	UPROPERTY(EditDefaultsOnly, Category="Input")
	UInputAction* CrouchAction;

	/** 打开 / 关闭背包。一个动作驱动一次切换，不需要 Started + Completed 两路 */
	UPROPERTY(EditDefaultsOnly, Category="Input")
	UInputAction* InventoryAction;

	// ========================================================================
	//  二、战斗 · 动画资源
	// ========================================================================

	/** 空手连招蒙太奇。三段 Section：Melee01 / Melee02 / Melee03 */
	UPROPERTY(EditDefaultsOnly, Category = "Combat|Animation")
	UAnimMontage* AttackMontage;

	/** 持剑的蒙太奇（剑的连招、拔剑 / 收剑）都在 ASwordmanCharacter 里，
	 *  父类不持有任何与剑相关的资源 */

	// ========================================================================
	//  三、战斗 · 连击配置
	// ========================================================================

	/** 连击窗口：上一段快播完时按下的攻击，多久之内算“接下一段” */
	UPROPERTY(EditAnywhere, Category = "Combat|Combo", meta = (ClampMin = 0, ClampMax = 5, Units = "s"))
	float ComboInputCacheTimeTolerance = 0.45f;

	/** 空手连招配置：Section 名 + 每段伤害（1 / 1 / 2） */
	UPROPERTY(EditAnywhere, Category = "Combat|Combo")
	TArray<FComboStepInfo> ComboSteps = {
		{ FName(TEXT("Melee01")), 1.0f },
		{ FName(TEXT("Melee02")), 1.0f },
		{ FName(TEXT("Melee03")), 2.0f }
	};

	/** 持剑的伤害表在 ASwordmanCharacter 里（SwordComboSteps），
	 *  父类只负责空手这一套 */

	// ========================================================================
	//  四、战斗 · 运行时状态
	// ========================================================================

	/** 是否正在播攻击蒙太奇：用来忽略连按，防止打断当前动作（普通成员，不需要 UPROPERTY） */
	bool bIsAttacking = false;

	/** 本次攻击是否在空中发起。只被 IsMoveLocked 读取：
	 *  地面连招靠根运动把人往前带，必须锁移动；空中攻击锁住会让角色在跳跃弧线上定住，
	 *  玩家失去 WASD 控制。跟着 bIsAttacking 一起置位 / 清零 */
	bool bIsAirAttacking = false;

	/** 攻击中那次按键发生的游戏时刻，供 CheckCombo 回看是否落在窗口内 */
	float CachedAttackInputTime = 0.0f;

	/** 当前连击段索引，纯运行时状态，不暴露 */
	int32 ComboCount = 0;

	/** 本次攻击实际播放的蒙太奇。DoAttack 开始时锁定，
	 *  后续跳段 / 伤害查询 / 结束回调全以它为准，避免中途状态变化串到另一套 */
	UPROPERTY(Transient)
	TObjectPtr<UAnimMontage> ActiveComboMontage;

	// ========================================================================
	//  五、近战判定参数
	// ========================================================================

	/** 从手骨往前扫多远 */
	UPROPERTY(EditAnywhere, Category = "Combat|Melee", meta = (ClampMin = 0, ClampMax = 500, Units = "cm"))
	float MeleeTraceDistance = 75.0f;

	/** 扫掠球的半径，决定“判定有多宽” */
	UPROPERTY(EditAnywhere, Category = "Combat|Melee", meta = (ClampMin = 0, ClampMax = 200, Units = "cm"))
	float MeleeTraceRadius = 75.0f;

	/** 兜底伤害：连击段索引越界时使用 */
	UPROPERTY(EditAnywhere, Category = "Combat|Melee", meta = (ClampMin = 0, ClampMax = 100))
	float MeleeDamage = 1.0f;

	/** 水平击退力度 */
	UPROPERTY(EditAnywhere, Category = "Combat|Melee", meta = (ClampMin = 0, ClampMax = 1000, Units = "cm/s"))
	float MeleeKnockbackImpulse = 250.0f;

	/** 上抛力度 */
	UPROPERTY(EditAnywhere, Category = "Combat|Melee", meta = (ClampMin = 0, ClampMax = 1000, Units = "cm/s"))
	float MeleeLaunchImpulse = 300.0f;

	// ========================================================================
	//  六、血量与 HUD
	// ========================================================================

	/** 最大血量。和模板 ACombatCharacter 同款，在角色蓝图里配 */
	UPROPERTY(EditAnywhere, Category = "Damage", meta = (ClampMin = 0, ClampMax = 100))
	float MaxHP = 5.0f;

	/** 当前血量。运行时由 TakeDamage 修改；蓝图只读，方便 HUD 做低血提示 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Damage", meta = (AllowPrivateAccess = "true"))
	float CurrentHP = 0.0f;

	/** 屏幕 HUD 血条的控件类。必须是 UCombatLifeBar 的子类，在角色蓝图的类默认值里指定 */
	UPROPERTY(EditDefaultsOnly, Category = "Damage")
	TSubclassOf<UCombatLifeBar> HUDWidgetClass;

	/** BeginPlay 里创建出来的 HUD 实例。只在运行时存在，不存进资产 */
	UPROPERTY(Transient)
	TObjectPtr<UCombatLifeBar> HUDWidget;

	// ========================================================================
	//  七、背包界面
	// ========================================================================

	/** 背包面板的控件类（WBP_Inventory）。不填时按 I 只会在日志里警告 */
	UPROPERTY(EditDefaultsOnly, Category = "Inventory|UI")
	TSubclassOf<UInventoryWidget> InventoryWidgetClass;

	/** 背包面板实例。第一次打开时创建，之后复用同一个 ——
	 *  界面不持有数据，所以关掉再开只需重新读一遍组件，不用重建控件树 */
	UPROPERTY(Transient)
	TObjectPtr<UInventoryWidget> InventoryWidget;

	/** 背包面板是否开着。同时参与 IsActionLocked / CanBeginAttack：
	 *  看背包时不该还能出招、跳、蹲、拔武器 */
	bool bInventoryOpen = false;

	// ========================================================================
	//  八、生命周期与输入转发
	// ========================================================================

	/** 绑定输入动作 */
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

	/** 初始化血量，并在本地玩家身上创建 HUD 血条 */
	virtual void BeginPlay() override;

	/** 移动输入的原始回调：把输入值解成二维向量后转交 DoMove */
	void Move(const FInputActionValue& Value);

	/** 视角输入的原始回调：把输入值解成二维向量后转交 DoLook */
	void Look(const FInputActionValue& Value);

	// ========================================================================
	//  九、战斗逻辑
	// ========================================================================

	/** 出招前的许可判断。基础角色没有装备要切换，一律放行；
	 *  做成虚函数是为了让子类能追加自己的限制，而父类不需要知道“剑”这种具体存在——
	 *  父类只回答“现在能不能起手”，具体原因由子类决定 */
	virtual bool CanBeginAttack() const;

	/** 攻击输入：按当前状态选蒙太奇并播放。蓝图 / UI 也能直接调用 */
	UFUNCTION(BlueprintCallable, Category="Combat")
	void DoAttack();

	/** 拔剑 / 收剑的整套流程在 ASwordmanCharacter 里，
	 *  父类不认识武器，只提供 DoAttack 这条出招入口 */

	/** 攻击开始时交给蓝图做表现（音效 / 特效）。C++ 只负责触发，不写实现 */
	UFUNCTION(BlueprintImplementableEvent, Category="Combat", meta=(DisplayName="On Attack Started"))
	void BP_OnAttackStarted();

	/** 连击推进到下一段时通知蓝图 */
	UFUNCTION(BlueprintImplementableEvent, Category = "Combat", meta = (DisplayName = "On Combo Step"))
	void BP_OnComboStep(int32 ComboStep);

	/** 按当前连击段取伤害 */
	float GetDamageForCurrentComboStep() const;

	/** 选出这次该播的蒙太奇。基础角色只有空手一套。
	 *  虚函数：持剑角色会重写它，在持剑时换成剑的连招 */
	virtual UAnimMontage* SelectComboMontage() const;

	/** 选出空中攻击的蒙太奇。基础角色没有空中动作，默认返回空 ——
	 *  含义是「跳起来按 A 什么也不发生」，与旧版“空中直接拒绝出招”的行为一致。
	 *  虚函数：有空中动作的角色重写它，DoAttack 会在下落时改调这个函数 */
	virtual UAnimMontage* SelectAirAttackMontage() const;

	/** 取出与 ActiveComboMontage 配套的连击配置，保证蒙太奇和伤害表不会错配。
	 *  虚函数：和 SelectComboMontage 配对，蒙太奇换到哪一套，伤害表就要跟着换 */
	virtual const TArray<FComboStepInfo>& GetActiveComboSteps() const;

	// ========================================================================
	//  十、死亡表现
	// ========================================================================

	/** 死亡时交给蓝图做表现（倒地动画 / 死亡音效 / Game Over）。C++ 只负责状态，表现留给蓝图 */
	UFUNCTION(BlueprintImplementableEvent, Category = "Combat", meta = (DisplayName = "On Death"))
	void BP_OnDeath();

	// ========================================================================
	//  十一、场景交互（拾取）
	// ========================================================================

	/** 交互（F）。和攻击、背包一样，按键在 C++ 里绑定，可交互物只提供入口 */
	UPROPERTY(EditDefaultsOnly, Category="Input")
	UInputAction* InteractAction;

	/** 当前站在哪个可拾取物的触发球里。
	 *  用 TWeakObjectPtr 而不是 TObjectPtr：拾取成功后那个 Actor 会被销毁，
	 *  弱指针会自动变空，这边不需要额外监听销毁事件也不会攥着野指针 */
	TWeakObjectPtr<APickupItem> CurrentPickup;

public:

	// ========================================================================
	//  构造函数
	// ========================================================================

	ALogSkylineCharacter();

	// ========================================================================
	//  输入 API（玩家输入与 UI 共用同一组入口）
	// ========================================================================

	/** 动作锁：攻击或换武器期间为真，用于「不许跳跃、不许蹲下」这类整动作拦截。
	 *  蓝图侧的输入逻辑（比如蹲下）也应当据此拦截，否则会出现连招中途蹲下、
	 *  角色高度突变导致打击判定和动画对不上的情况。
	 *  注意：移动不走这个函数，走 IsMoveLocked —— 换武器期间必须允许 WASD。
	 *  虚函数：子类有自己的动作（比如换武器）时重写它，追加自己的锁 */
	UFUNCTION(BlueprintPure, Category="Combat")
	virtual bool IsActionLocked() const;

	/** 移动锁：只在攻击期间为真，专管「能不能走」这一条。
	 *  和 IsActionLocked 的分工：那个锁整动作（移动 / 跳跃 / 蹲下一起停），
	 *  这个只锁移动 —— 换武器是原地动作，玩家在空中换武器时还要靠 WASD 控制飘移方向，
	 *  一并锁掉会让角色悬在半空动不了。
	 *  虚函数：以后若有角色换武器时也必须站定（比如重甲），override 它即可 */
	virtual bool IsMoveLocked() const;

	/** 处理移动：Right 为左右、Forward 为前后 */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoMove(float Right, float Forward);

	/** 处理视角：Yaw 为水平偏航、Pitch 为俯仰 */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoLook(float Yaw, float Pitch);

	/** 起跳 */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoJumpStart();

	/** 停止跳跃（松开跳跃键时调用，决定最终能跳多高） */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoJumpEnd();

	/** 蹲下（按下蹲键时调用）。攻击 / 换武器期间会被动作锁拒绝：
	 *  连招是靠根运动把角色往前带，中途降低胶囊体高度会让动画和碰撞对不上 */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoCrouchStart();

	/** 站起（松开蹲键时调用）。这里不做动作锁判断：
	 *  蹲下后开始攻击、攻击途中松手，如果拦住站起，玩家会一直卡在蹲姿直到再按一次 C。
	 *  蹲姿只影响胶囊体高度，引擎自己会处理头顶空间不足的情况 */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoCrouchEnd();

	/** 打开 / 关闭背包面板。
	 *  面板开着时屏蔽移动与视角输入 —— 否则 WASD 会让角色在面板背后照常跑动，
	 *  而且玩家看不到自己在往哪走。
	 *  这一版只做「查看」：不显示鼠标、不切 UI 输入模式，所以也不需要点击格子 */
	UFUNCTION(BlueprintCallable, Category="Inventory")
	void DoToggleInventory();

	/** 交互：按 F 时调用。没有站在可交互物旁边就什么也不做。
	 *  复用 IsActionLocked：看背包、攻击、换武器期间不该还能顺手捡东西 */
	UFUNCTION(BlueprintCallable, Category="Interaction")
	void DoInteract();

	// ========================================================================
	//  相机访问器
	// ========================================================================

	/** 取弹簧臂组件 */
	FORCEINLINE class USpringArmComponent* GetCameraBoom() const { return CameraBoom; }

	/** 取跟随相机组件 */
	FORCEINLINE class UCameraComponent* GetFollowCamera() const { return FollowCamera; }

	/** 取背包组件。外部一律通过它访问背包，不要用 FindComponentByClass + Cast */
	FORCEINLINE UInventoryComponent* GetInventory() const { return Inventory; }

	/** 登记 / 清空「当前可交互对象」，由拾取物的重叠回调调用。
	 *  切换时会关掉旧对象的提示、打开新对象的提示，保证屏幕上只有一个「按 F 拾取」 */
	void SetCurrentPickup(APickupItem* InPickup);

	FORCEINLINE APickupItem* GetCurrentPickup() const { return CurrentPickup.Get(); }

	// ========================================================================
	//  ICombatAttacker 接口实现（由动画通知调用）
	// ========================================================================

	/** 在指定骨骼处做一次近战扫掠判定 */
	virtual void DoAttackTrace(FName DamageSourceBone) override;

	/** 连击检查：回看缓存窗口，决定是否跳到下一段 */
	virtual void CheckCombo() override;

	/** 蓄力攻击检查（当前未使用） */
	virtual void CheckChargedAttack() override;

	// ========================================================================
	//  ICombatDamageable 接口实现 + 引擎标准伤害入口
	// ========================================================================

	/** 受击入口之一：转发给 TakeDamage，并在成功后施加击退 */
	virtual void ApplyDamage(float Damage, AActor* DamageCauser, const FVector& DamageLocation, const FVector& DamageImpulse) override;

	/** 血量归零时的处理：禁用移动、收起血条、通知蓝图 */
	virtual void HandleDeath() override;

	/** 治疗（当前未实现） */
	virtual void ApplyHealing(float Healing, AActor* Healer) override;

	/** 受击预警（当前未实现） */
	virtual void NotifyDanger(const FVector& DangerLocation, AActor* DangerSource) override;

	/** 引擎标准伤害入口。ApplyDamage 和 GameplayStatics::ApplyDamage 最终都汇总到这里 */
	virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

	// ========================================================================
	//  调试命令（只在 PIE 控制台里有效）
	// ========================================================================

	/** 【临时测试】PIE 控制台输入 DamageSelf 1 给自己扣血，用来验证 HUD。验证完删掉 */
	UFUNCTION(Exec)
	void DamageSelf(float Amount = 1.0f);

	/** 【临时测试】给背包加物品，参数是物品资产的路径。
	 *  例：AddTestItem /Game/Myplayer/Items/DA_Herb 5 */
	UFUNCTION(Exec)
	void AddTestItem(const FString& AssetPath, int32 Amount = 1);

	/** 【临时测试】把背包内容打到 Output Log */
	UFUNCTION(Exec)
	void DumpInventory();

	/** 控制台开关背包面板。没配 IA_Inventory 时也能先看界面长什么样 */
	UFUNCTION(Exec)
	void ToggleInventory();

};
